#include "cataloghelper.h"
#include "http.h" // traceElapsedMs（只有 OPS_TRACE_CATALOG 用到）

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <QStandardPaths>
#include <cstdio>

namespace {

const int kRequestTimeoutMs = 3000;

// 助手用 json_obj_raw 拼应答：数字/布尔是 JSON 字面量，但 meta 里的值都带引号（字符串）。
// 两种形状都兼容。
int jsonInt(const QJsonValue &v)
{
    if (v.isDouble())
        return v.toInt();
    if (v.isString())
        return v.toString().toInt();
    return 0;
}

QString jsonString(const QJsonObject &o, const char *a, const char *b = nullptr)
{
    const QJsonValue v = o.value(QLatin1String(a));
    if (v.isString())
        return v.toString();
    if (b) {
        const QJsonValue w = o.value(QLatin1String(b));
        if (w.isString())
            return w.toString();
    }
    return {};
}

} // namespace

CatalogHelper::CatalogHelper(QObject *parent)
    : QObject(parent)
{
    // 子进程的 stderr 直接透传到我们的 stderr，方便定位问题（也不会把管道撑满）。
    m_proc.setProcessChannelMode(QProcess::ForwardedErrorChannel);
}

CatalogHelper::~CatalogHelper()
{
    stopServe();
}

QString CatalogHelper::helperPath()
{
    const QString env = qEnvironmentVariable("OMART_CATALOG_HELPER");
    if (!env.isEmpty())
        return env;
    const QString next = QCoreApplication::applicationDirPath() + QStringLiteral("/omart-catalog");
    if (QFileInfo::exists(next))
        return next;
    return QStringLiteral("omart-catalog");
}

QString CatalogHelper::dbPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/catalog.sqlite");
}

QString CatalogHelper::jsonTempPath()
{
    return dbPath() + QStringLiteral(".json.tmp");
}

bool CatalogHelper::dbExists() const
{
    return QFileInfo::exists(dbPath());
}

CatalogEntry CatalogHelper::entryFromJson(const QJsonObject &o)
{
    CatalogEntry e;
    e.id = jsonString(o, "id");
    e.slug = e.id;
    e.name = jsonString(o, "name");
    if (e.name.isEmpty())
        e.name = e.id;
    e.description = jsonString(o, "description", "summary");
    e.author = jsonString(o, "author");
    e.version = jsonString(o, "version");
    e.category = jsonString(o, "category");
    e.kind = jsonString(o, "kind");
    e.license = jsonString(o, "license");
    e.repo = jsonString(o, "repo");
    e.installCommand = jsonString(o, "installCommand");
    e.installNote = jsonString(o, "installNote");
    e.status = jsonString(o, "status");
    e.verification = jsonString(o, "verification", "verificationStatus");
    e.addedDate = jsonString(o, "addedAt");
    e.updatedAt = jsonString(o, "updatedAt");
    e.initials = jsonString(o, "initials");
    e.thumb = jsonString(o, "thumb", "previewThumbnail");
    e.detail = jsonString(o, "detail", "previewImage");
    e.tags = o.value(QLatin1String("tags")).toVariant().toStringList();
    e.stars = o.value(QLatin1String("stars")).toInt();
    e.installable = o.value(QLatin1String("installable")).toBool();
    e.builtin = o.value(QLatin1String("builtin")).toBool();
    return e;
}

bool CatalogHelper::ensureServe()
{
    if (m_serving && m_proc.state() == QProcess::Running)
        return true;
    return startServe();
}

bool CatalogHelper::startServe()
{
    stopServe();
    const QString db = dbPath();
    if (!QFileInfo::exists(db))
        return false;
    m_proc.setProgram(helperPath());
    m_proc.setArguments({QStringLiteral("serve"), db});
    m_proc.start();
    if (!m_proc.waitForStarted(3000)) {
        stopServe();
        return false;
    }
    m_buf.clear();
    m_serving = true;
    if (qEnvironmentVariableIsSet("OPS_TRACE_CATALOG"))
        fprintf(stderr, "[catalog] helper started: pid %lld (%s serve) at %lld ms\n",
                (long long)m_proc.processId(), qPrintable(helperPath()), (long long)traceElapsedMs());
    // 握手：确认子进程已经能应答（同时把 DB 打开）。
    QJsonObject r;
    if (!transact(QByteArray("{\"cmd\":\"ping\"}\n"), r, kRequestTimeoutMs) || !r.value(QLatin1String("ok")).toBool()) {
        if (qEnvironmentVariableIsSet("OPS_TRACE_CATALOG"))
            fprintf(stderr, "[catalog] helper ping failed\n");
        stopServe();
        return false;
    }
    // 新子进程的 installed 表是空的；把上次推过的已装集合补上，重启对调用方透明。
    if (m_installedKnown && !m_installedIds.isEmpty()) {
        QJsonObject req{{QStringLiteral("cmd"), QStringLiteral("installed")}};
        req.insert(QStringLiteral("ids"), QJsonArray::fromStringList(m_installedIds));
        QJsonObject resp;
        if (!transact(QJsonDocument(req).toJson(QJsonDocument::Compact) + '\n', resp, kRequestTimeoutMs)
            || !resp.value(QLatin1String("ok")).toBool()) {
            stopServe();
            return false;
        }
    }
    return true;
}

void CatalogHelper::stopServe()
{
    m_serving = false;
    m_buf.clear();
    if (m_proc.state() != QProcess::NotRunning) {
        // serve 读到 stdin EOF 会自己退出；给一点时间，不行就杀掉。
        m_proc.closeWriteChannel();
        if (!m_proc.waitForFinished(500)) {
            m_proc.kill();
            m_proc.waitForFinished(500);
        }
    }
}

bool CatalogHelper::readLine(QByteArray &line, int timeoutMs)
{
    QElapsedTimer t;
    t.start();
    while (true) {
        const int nl = m_buf.indexOf('\n');
        if (nl >= 0) {
            line = m_buf.left(nl);
            m_buf.remove(0, nl + 1);
            return true;
        }
        const int remain = timeoutMs - int(t.elapsed());
        if (remain <= 0)
            return false;
        if (!m_proc.waitForReadyRead(remain))
            return false;
        m_buf += m_proc.readAllStandardOutput();
    }
}

bool CatalogHelper::transact(const QByteArray &payload, QJsonObject &reply, int timeoutMs)
{
    if (m_proc.state() != QProcess::Running)
        return false;
    QElapsedTimer t;
    t.start();
    if (m_proc.write(payload) != payload.size())
        return false;
    if (m_proc.bytesToWrite() > 0 && !m_proc.waitForBytesWritten(timeoutMs))
        return false;
    QByteArray line;
    if (!readLine(line, timeoutMs))
        return false;
    const QJsonDocument doc = QJsonDocument::fromJson(line);
    if (!doc.isObject())
        return false;
    reply = doc.object();
    ++m_requestCount;
    m_requestMs += t.elapsed();
    return true;
}

bool CatalogHelper::send(const QJsonObject &req, QJsonObject &reply, int timeoutMs)
{
    const QByteArray payload = QJsonDocument(req).toJson(QJsonDocument::Compact) + '\n';
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (!m_serving && !startServe())
            return false;
        if (transact(payload, reply, timeoutMs))
            return true;
        // 子进程没应答/崩了/输出不是 JSON：杀掉，下一次循环重起一个新 serve。
        ++m_restarts;
        stopServe();
        emit restarted();
    }
    return false;
}

CatalogHelper::Meta CatalogHelper::meta()
{
    Meta m;
    QJsonObject r;
    if (!send(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("meta")}}, r))
        return m;
    if (!r.value(QLatin1String("ok")).toBool())
        return m;
    m.ok = true;
    m.schema = r.value(QLatin1String("schema")).toString();
    m.etag = r.value(QLatin1String("etag")).toString();
    m.count = jsonInt(r.value(QLatin1String("count")));
    const QJsonValue b = r.value(QLatin1String("built_at"));
    if (b.isString() || b.isDouble())
        m.builtAt = b.toVariant().toString();
    return m;
}

CatalogHelper::Facets CatalogHelper::facets()
{
    Facets f;
    QJsonObject r;
    if (!send(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("facets")}}, r))
        return f;
    if (!r.value(QLatin1String("ok")).toBool())
        return f;
    f.ok = true;
    f.total = jsonInt(r.value(QLatin1String("total")));
    const auto toList = [](const QJsonValue &v) {
        QVariantList out;
        const QJsonArray arr = v.toArray();
        for (const QJsonValue &e : arr) {
            const QJsonObject o = e.toObject();
            QVariantMap m;
            m.insert(QStringLiteral("value"), o.value(QLatin1String("value")).toString());
            m.insert(QStringLiteral("count"), jsonInt(o.value(QLatin1String("count"))));
            out.append(m);
        }
        return out;
    };
    f.categories = toList(r.value(QLatin1String("categories")));
    f.kinds = toList(r.value(QLatin1String("kinds")));
    return f;
}

bool CatalogHelper::setInstalled(const QStringList &ids)
{
    m_installedIds = ids;
    m_installedKnown = true;
    QJsonObject r;
    QJsonObject req{{QStringLiteral("cmd"), QStringLiteral("installed")}};
    req.insert(QStringLiteral("ids"), QJsonArray::fromStringList(ids));
    return send(req, r) && r.value(QLatin1String("ok")).toBool();
}

CatalogHelper::QueryResult CatalogHelper::query(const QString &q, const QString &sort, const QString &category,
                                                const QString &kind, bool onlyInstalled, int offset, int limit)
{
    QueryResult out;
    QJsonObject req{
        {QStringLiteral("cmd"), QStringLiteral("query")},
        {QStringLiteral("q"), q},
        {QStringLiteral("sort"), sort},
        {QStringLiteral("category"), category},
        {QStringLiteral("kind"), kind},
        {QStringLiteral("only"), onlyInstalled},
        {QStringLiteral("offset"), offset},
        {QStringLiteral("limit"), limit},
    };
    QJsonObject r;
    if (!send(req, r)) {
        out.error = QStringLiteral("catalog helper did not respond");
        return out;
    }
    if (!r.value(QLatin1String("ok")).toBool()) {
        out.error = r.value(QLatin1String("error")).toString();
        return out;
    }
    out.ok = true;
    out.total = jsonInt(r.value(QLatin1String("total")));
    const QJsonArray arr = r.value(QLatin1String("rows")).toArray();
    out.rows.reserve(arr.size());
    for (const QJsonValue &v : arr)
        out.rows.push_back(entryFromJson(v.toObject()));
    return out;
}

bool CatalogHelper::ping()
{
    QJsonObject r;
    return send(QJsonObject{{QStringLiteral("cmd"), QStringLiteral("ping")}}, r)
           && r.value(QLatin1String("ok")).toBool();
}

CatalogHelper::IndexResult CatalogHelper::indexFile(const QString &jsonPath, const QString &dbPath, const QString &etag)
{
    IndexResult res;
    QProcess p;
    p.setProgram(helperPath());
    // 用法：omart-catalog index <catalog.json> <db.sqlite> [etag]（etag 是位置参数）。
    QStringList args{QStringLiteral("index"), jsonPath, dbPath};
    if (!etag.isEmpty())
        args << etag;
    p.setArguments(args);
    p.start();
    if (!p.waitForStarted(5000)) {
        res.error = QStringLiteral("Could not start %1").arg(helperPath());
        return res;
    }
    if (!p.waitForFinished(120000)) {
        p.kill();
        p.waitForFinished(1000);
        res.error = QStringLiteral("Index build timed out");
        return res;
    }
    const QByteArray out = p.readAllStandardOutput();
    const QByteArray err = p.readAllStandardError();
    const QList<QByteArray> lines = out.split('\n');
    for (const QByteArray &line : lines) {
        if (line.trimmed().isEmpty())
            continue;
        const QJsonDocument doc = QJsonDocument::fromJson(line);
        if (!doc.isObject())
            continue;
        const QJsonObject o = doc.object();
        res.ok = o.value(QLatin1String("ok")).toBool() && p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
        res.count = jsonInt(o.value(QLatin1String("count")));
        res.tookMs = jsonInt(o.value(QLatin1String("took_ms")));
        if (!res.ok)
            res.error = o.value(QLatin1String("error")).toString();
        break;
    }
    if (!res.ok) {
        if (res.error.isEmpty())
            res.error = QString::fromUtf8(err.trimmed());
        if (res.error.isEmpty())
            res.error = QStringLiteral("omart-catalog index failed (exit %1)").arg(p.exitCode());
    }
    return res;
}
