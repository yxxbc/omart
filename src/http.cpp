#include "http.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <cstdio>
#include <QEventLoop>
#include <QJsonDocument>
#include <QJsonObject>
#include <QThread>
#include <QFile>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QStandardPaths>
#include <QTimer>

namespace {

QElapsedTimer &traceClock()
{
    static QElapsedTimer t;
    return t;
}

struct TraceClockInit {
    TraceClockInit() { traceClock().start(); }
};
const TraceClockInit g_traceClockInit;

bool transientError(QNetworkReply::NetworkError e)
{
    switch (e) {
    case QNetworkReply::ConnectionRefusedError:
    case QNetworkReply::RemoteHostClosedError:
    case QNetworkReply::HostNotFoundError:
    case QNetworkReply::TimeoutError:
    case QNetworkReply::TemporaryNetworkFailureError:
    case QNetworkReply::NetworkSessionFailedError:
    case QNetworkReply::UnknownNetworkError:
    case QNetworkReply::ProxyTimeoutError:
    case QNetworkReply::ProxyConnectionRefusedError:
    case QNetworkReply::ProxyConnectionClosedError:
    case QNetworkReply::ServiceUnavailableError:
        return true;
    default:
        return false;
    }
}

QString responseEtag(QNetworkReply *reply)
{
    const QVariant v = reply->header(QNetworkRequest::ETagHeader);
    return v.toString();
}

} // namespace

Http::Http(QObject *parent)
    : QObject(parent)
{
    m_nam.setAutoDeleteReplies(false);
}

QString Http::userAgent()
{
    return QStringLiteral("OmarchyPluginStore/0.1 (native Qt client)");
}

qint64 traceElapsedMs()
{
    return traceClock().elapsed();
}

void Http::getJson(const QString &url, const QString &tag)
{
    request(url, tag, 0);
}

void Http::getJsonStale(const QString &url, const QString &tag)
{
    QByteArray cached;
    QString etag;
    const bool haveCache = cacheLoad(QUrl(url), cached, etag) && !cached.isEmpty();
    if (haveCache) {
        if (qEnvironmentVariableIsSet("OPS_TRACE_HTTP"))
            fprintf(stderr, "[http] stale %s (cache %d bytes) at %lld ms\n", qPrintable(tag), int(cached.size()),
                    (long long)traceElapsedMs());
        emit got(tag, cached);
    }
    request(url, tag, 0, haveCache, haveCache ? cached : QByteArray());
}

void Http::getJsonConditional(const QString &url, const QString &tag, const QString &etag)
{
    requestConditional(url, tag, etag, 0);
}

QString Http::lastEtag(const QString &url) const
{
    return m_lastEtag.value(url);
}

void Http::requestConditional(const QString &url, const QString &tag, const QString &etag, int attempt)
{
    const QUrl u(url);
    if (!u.isValid()) {
        emit failed(tag, QStringLiteral("invalid URL: %1").arg(url));
        return;
    }

    QNetworkRequest req(u);
    req.setHeader(QNetworkRequest::UserAgentHeader, userAgent());
    req.setRawHeader("Accept", "application/json");
    req.setTransferTimeout(20000);
    req.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    if (!etag.isEmpty())
        req.setRawHeader("If-None-Match", etag.toUtf8());

    QNetworkReply *reply = m_nam.get(req);
    reply->setProperty("url", url);
    reply->setProperty("tag", tag);
    reply->setProperty("etag", etag);
    reply->setProperty("attempt", attempt);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QString url = reply->property("url").toString();
        const QString tag = reply->property("tag").toString();
        const QString etag = reply->property("etag").toString();
        const int attempt = reply->property("attempt").toInt();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QString errString = reply->errorString();
        const QByteArray body = reply->readAll();
        const QString newEtag = responseEtag(reply);
        reply->deleteLater();

        if (status == 304) {
            if (qEnvironmentVariableIsSet("OPS_TRACE_HTTP"))
                fprintf(stderr, "[http] 304 %s at %lld ms\n", qPrintable(tag), (long long)traceElapsedMs());
            emit notModified(tag);
            return;
        }

        if (status == 200 && err == QNetworkReply::NoError) {
            // 不写 http 磁盘缓存：17 MB 正文由目录的 SQLite 索引保存。
            if (!newEtag.isEmpty())
                m_lastEtag.insert(url, newEtag);
            if (qEnvironmentVariableIsSet("OPS_TRACE_HTTP"))
                fprintf(stderr, "[http] 200 %s (%d bytes, etag %s) at %lld ms\n", qPrintable(tag), int(body.size()),
                        qPrintable(newEtag), (long long)traceElapsedMs());
            emit got(tag, body);
            return;
        }

        if (attempt < 2 && status == 0 && transientError(err)) {
            QTimer::singleShot(600 * (attempt + 1), this, [this, url, tag, etag, attempt]() {
                requestConditional(url, tag, etag, attempt + 1);
            });
            return;
        }

        if (status != 0)
            emit failed(tag, QStringLiteral("HTTP %1").arg(status));
        else
            emit failed(tag, errString.isEmpty() ? QStringLiteral("network error") : errString);
    });
}

void Http::request(const QString &url, const QString &tag, int attempt, bool haveStale, const QByteArray &staleBody)
{
    const QUrl u(url);
    if (!u.isValid()) {
        emit failed(tag, QStringLiteral("invalid URL: %1").arg(url));
        return;
    }

    QNetworkRequest req(u);
    req.setHeader(QNetworkRequest::UserAgentHeader, userAgent());
    req.setRawHeader("Accept", "application/json");
    req.setTransferTimeout(20000);
    req.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);

    QByteArray cached;
    QString etag;
    if (cacheLoad(u, cached, etag) && !etag.isEmpty())
        req.setRawHeader("If-None-Match", etag.toUtf8());

    QNetworkReply *reply = m_nam.get(req);
    reply->setProperty("url", url);
    reply->setProperty("tag", tag);
    reply->setProperty("attempt", attempt);
    reply->setProperty("haveStale", haveStale);
    reply->setProperty("staleBody", staleBody);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const bool haveStale = reply->property("haveStale").toBool();
        const QByteArray staleBody = reply->property("staleBody").toByteArray();
        const QString url = reply->property("url").toString();
        const QString tag = reply->property("tag").toString();
        const int attempt = reply->property("attempt").toInt();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QString errString = reply->errorString();
        const QByteArray body = reply->readAll();
        const QString etag = responseEtag(reply);
        reply->deleteLater();

        if (status == 304) {
            if (haveStale)
                return; // the cached body was already delivered
            QByteArray cachedBody;
            QString cachedEtag;
            if (cacheLoad(QUrl(url), cachedBody, cachedEtag)) {
                if (qEnvironmentVariableIsSet("OPS_TRACE_HTTP"))
                    fprintf(stderr, "[http] 304 %s (cache %d bytes) at %lld ms\n", qPrintable(tag), int(cachedBody.size()), (long long)traceElapsedMs());
                emit got(tag, cachedBody);
                return;
            }
            // Cache vanished between the request and the 304: just fetch it again.
            if (attempt < 2) {
                QTimer::singleShot(200, this, [this, url, tag, attempt]() { request(url, tag, attempt + 1); });
                return;
            }
            emit failed(tag, QStringLiteral("304 but no cached body"));
            return;
        }

        if (status == 200 && err == QNetworkReply::NoError) {
            cacheStore(QUrl(url), body, etag);
            if (qEnvironmentVariableIsSet("OPS_TRACE_HTTP"))
                fprintf(stderr, "[http] 200 %s (%d bytes) at %lld ms\n", qPrintable(tag), int(body.size()), (long long)traceElapsedMs());
            if (haveStale && body == staleBody)
                return; // unchanged body: the stale copy already shown
            emit got(tag, body);
            return;
        }

        if (attempt < 2 && status == 0 && transientError(err)) {
            QTimer::singleShot(600 * (attempt + 1), this, [this, url, tag, attempt, haveStale, staleBody]() {
                request(url, tag, attempt + 1, haveStale, staleBody);
            });
            return;
        }

        if (haveStale)
            return; // best-effort revalidation of what is already on screen

        if (status != 0)
            emit failed(tag, QStringLiteral("HTTP %1").arg(status));
        else
            emit failed(tag, errString.isEmpty() ? QStringLiteral("network error") : errString);
    });
}

QByteArray Http::fetch(const QUrl &url, int *status, QString *error, int retries, int timeoutMs)
{
    QByteArray out;
    int lastStatus = 0;
    QString lastError;

    for (int attempt = 0; attempt <= retries; ++attempt) {
        QNetworkRequest req(url);
        req.setHeader(QNetworkRequest::UserAgentHeader, userAgent());
        req.setTransferTimeout(timeoutMs);
        req.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);

        QNetworkReply *reply = m_nam.get(req);
        QEventLoop loop;
        QTimer timer;
        timer.setSingleShot(true);
        bool timedOut = false;
        connect(&timer, &QTimer::timeout, &loop, [&]() { timedOut = true; loop.quit(); });
        connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
        timer.start(timeoutMs + 500);
        loop.exec();
        timer.stop();

        if (timedOut && !reply->isFinished()) {
            reply->abort();
            lastError = QStringLiteral("timeout");
            lastStatus = 0;
            reply->deleteLater();
            if (attempt < retries)
                QThread::msleep(400 * (attempt + 1));
            continue;
        }

        lastStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        if (lastStatus == 200 && err == QNetworkReply::NoError) {
            out = reply->readAll();
            reply->deleteLater();
            if (status)
                *status = lastStatus;
            if (error)
                error->clear();
            return out;
        }

        lastError = (lastStatus != 0) ? QStringLiteral("HTTP %1").arg(lastStatus) : reply->errorString();
        reply->deleteLater();
        if (attempt < retries && (lastStatus == 0 || lastStatus >= 500))
            QThread::msleep(400 * (attempt + 1));
        else if (!transientError(err) && lastStatus != 0)
            break;
    }

    if (status)
        *status = lastStatus;
    if (error)
        *error = lastError;
    return {};
}

void Http::clearCache()
{
    QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/http").removeRecursively();
}

QString Http::cacheBase(const QUrl &url) const
{
    const QByteArray hash = QCryptographicHash::hash(url.toString().toUtf8(), QCryptographicHash::Sha1).toHex();
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/http";
    QDir().mkpath(dir);
    return dir + "/" + hash;
}

bool Http::cacheLoad(const QUrl &url, QByteArray &body, QString &etag) const
{
    const QString base = cacheBase(url);
    QFile f(base + ".dat");
    if (!f.open(QIODevice::ReadOnly))
        return false;
    body = f.readAll();
    QFile m(base + ".meta");
    if (m.open(QIODevice::ReadOnly)) {
        const QJsonDocument doc = QJsonDocument::fromJson(m.readAll());
        etag = doc.object().value("etag").toString();
    }
    return true;
}

void Http::cacheStore(const QUrl &url, const QByteArray &body, const QString &etag)
{
    const QString base = cacheBase(url);
    QFile f(base + ".dat");
    if (f.open(QIODevice::WriteOnly))
        f.write(body);
    QJsonObject meta;
    meta.insert("etag", etag);
    meta.insert("url", url.toString());
    meta.insert("stored_at", QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    QFile m(base + ".meta");
    if (m.open(QIODevice::WriteOnly))
        m.write(QJsonDocument(meta).toJson(QJsonDocument::Compact));
}
