#include "http.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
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

void Http::getJson(const QString &url, const QString &tag)
{
    request(url, tag, 0);
}

void Http::request(const QString &url, const QString &tag, int attempt)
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
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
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
            QByteArray cachedBody;
            QString cachedEtag;
            if (cacheLoad(QUrl(url), cachedBody, cachedEtag)) {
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
            emit got(tag, body);
            return;
        }

        if (attempt < 2 && status == 0 && transientError(err)) {
            QTimer::singleShot(600 * (attempt + 1), this, [this, url, tag, attempt]() { request(url, tag, attempt + 1); });
            return;
        }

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
