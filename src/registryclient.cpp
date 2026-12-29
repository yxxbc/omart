#include "registryclient.h"
#include "verifier.h"

#include <QDir>
#include <QDirIterator>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QUrlQuery>
#include <QVersionNumber>

namespace {

// 公钥固定文件的路径：按注册表主机名分开存，staging（plugins-2）和正式（plugins）
// 各自固定自己的密钥，不会因为换基址而互相拒绝。
QString signingKeyPinPath(const QString &base)
{
    QString host = QUrl(base).host();
    if (host.isEmpty())
        host = QStringLiteral("default");
    QString safe;
    safe.reserve(host.size());
    for (const QChar c : host) {
        if (c.isLetterOrNumber() || c == QLatin1Char('.') || c == QLatin1Char('-'))
            safe += c;
        else
            safe += QLatin1Char('_');
    }
    return RegistryClient::stateDir() + QStringLiteral("/signing-key-") + safe + QStringLiteral(".pub");
}

// 版本排序用的解析：返回解析出的 QVersionNumber，后缀（预发布标签）单独取出；
// 解析失败时返回 null（isNull() 为 true）。
QVersionNumber parseVersion(const QString &vers, QString *suffix)
{
    qsizetype suffixIndex = 0;
    const QVersionNumber num = QVersionNumber::fromString(QStringView(vers), &suffixIndex);
    if (suffix)
        *suffix = num.isNull() ? QString() : vers.mid(suffixIndex);
    return num;
}

// true 表示 candidate 比 best 更新。两边都解析不了时退回索引顺序（不替换）。
bool versionIsNewer(const QString &candidate, const QString &best)
{
    QString candSuffix, bestSuffix;
    const QVersionNumber cand = parseVersion(candidate, &candSuffix);
    const QVersionNumber cur = parseVersion(best, &bestSuffix);
    if (cand.isNull() || cur.isNull())
        return false;
    const int c = QVersionNumber::compare(cand, cur);
    if (c != 0)
        return c > 0;
    // 同一版本号：正式版（无后缀）高于预发布；两边都有后缀则按字符串比。
    if (candSuffix == bestSuffix)
        return false;
    if (candSuffix.isEmpty())
        return true;
    if (bestSuffix.isEmpty())
        return false;
    return candSuffix > bestSuffix;
}

bool runProcess(const QString &program, const QStringList &args, QByteArray *out = nullptr, int timeoutMs = 60000)
{
    QProcess p;
    p.setProcessChannelMode(QProcess::MergedChannels);
    p.start(program, args);
    if (!p.waitForStarted(3000))
        return false;
    if (!p.waitForFinished(timeoutMs)) {
        p.kill();
        p.waitForFinished(1000);
        return false;
    }
    if (out)
        *out = p.readAll();
    return p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
}

QString textOf(const QByteArray &bytes)
{
    return QString::fromUtf8(bytes).trimmed();
}

QJsonObject readJsonFile(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(f.readAll()).object();
}

void writeJsonFile(const QString &path, const QJsonObject &obj)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly))
        f.write(QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

bool scanTarEntries(const QString &tarPath, QString &err)
{
    QByteArray listing;
    if (!runProcess(QStringLiteral("tar"), {QStringLiteral("-tzf"), tarPath}, &listing, 60000)) {
        err = QStringLiteral("cannot read the archive");
        return false;
    }
    const QList<QByteArray> lines = listing.split('\n');
    for (const QByteArray &raw : lines) {
        const QString name = QString::fromUtf8(raw).trimmed();
        if (name.isEmpty())
            continue;
        // 拒绝绝对路径与任何 ".." 路径分量（"a..b" 这样的普通文件名不受影响）
        bool unsafe = name.startsWith(QLatin1Char('/'));
        const QStringList segments = name.split(QLatin1Char('/'));
        for (const QString &seg : segments) {
            if (seg == QLatin1String(".."))
                unsafe = true;
        }
        if (unsafe) {
            err = QStringLiteral("archive contains an unsafe path: %1").arg(name);
            return false;
        }
    }

    QByteArray verbose;
    if (!runProcess(QStringLiteral("tar"), {QStringLiteral("-tvzf"), tarPath}, &verbose, 60000)) {
        err = QStringLiteral("cannot list the archive");
        return false;
    }
    const QList<QByteArray> vlines = verbose.split('\n');
    for (const QByteArray &raw : vlines) {
        if (raw.trimmed().isEmpty())
            continue;
        const char type = raw.at(0);
        if (type != '-' && type != 'd') {
            err = QStringLiteral("archive contains non-regular files (links/devices); refusing");
            return false;
        }
    }
    return true;
}

bool treeHasSymlink(const QString &dir)
{
    QDirIterator it(dir, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        if (it.fileInfo().isSymLink())
            return true;
    }
    return false;
}

bool copyTree(const QString &from, const QString &to)
{
    if (!QDir().mkpath(to))
        return false;
    QDirIterator it(from, QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString src = it.next();
        const QString rel = QDir(from).relativeFilePath(src);
        const QString dst = to + QLatin1Char('/') + rel;
        if (it.fileInfo().isDir()) {
            QDir().mkpath(dst);
        } else {
            QDir().mkpath(QFileInfo(dst).absolutePath());
            QFile::remove(dst);
            if (!QFile::copy(src, dst))
                return false;
        }
    }
    return true;
}

} // namespace

RegistryClient::RegistryClient(Log log)
    : m_log(std::move(log))
{
}

RegistryClient::~RegistryClient() = default;

void RegistryClient::log(const QString &line) const
{
    if (m_log)
        m_log(line);
}

QString RegistryClient::defaultBaseUrl()
{
    const QByteArray env = qgetenv("OMARCHY_PLUGIN_STORE_REGISTRY");
    if (!env.isEmpty())
        return QString::fromUtf8(env);
    return QStringLiteral("https://plugins-2.omarchy.org");
}

void RegistryClient::setBaseUrl(const QString &base)
{
    m_base = base;
    while (m_base.endsWith(QLatin1Char('/')))
        m_base.chop(1);
}

QString RegistryClient::baseUrl() const
{
    return m_base.isEmpty() ? defaultBaseUrl() : m_base;
}

QString RegistryClient::stateDir()
{
    QString base = QString::fromLocal8Bit(qgetenv("XDG_STATE_HOME"));
    if (base.isEmpty())
        base = QDir::homePath() + QStringLiteral("/.local/state");
    return base + QStringLiteral("/omarchy-plugin-store");
}

QString RegistryClient::pluginsDir()
{
    return QDir::homePath() + QStringLiteral("/.config/omarchy/plugins");
}

bool RegistryClient::omarchyAvailable()
{
    return !QStandardPaths::findExecutable(QStringLiteral("omarchy")).isEmpty();
}

QUrl RegistryClient::sigUrl(const QUrl &url, qint64 generation)
{
    QUrl su(url);
    su.setPath(su.path() + QStringLiteral(".sig"));
    if (generation > 0) {
        QUrlQuery q;
        q.addQueryItem(QStringLiteral("g"), QString::number(generation));
        su.setQuery(q);
    }
    return su;
}

QByteArray RegistryClient::fetch(const QUrl &url, QString *err, int retries, int timeoutMs)
{
    QString lastError;
    for (int attempt = 0; attempt <= retries; ++attempt) {
        QNetworkRequest req(url);
        req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("OmarchyPluginStore/0.1 (native Qt client)"));
        req.setTransferTimeout(timeoutMs);
        req.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);

        QNetworkReply *reply = m_nam.get(req);
        QEventLoop loop;
        QTimer timer;
        timer.setSingleShot(true);
        bool timedOut = false;
        QObject::connect(&timer, &QTimer::timeout, &loop, [&]() {
            timedOut = true;
            loop.quit();
        });
        QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
        timer.start(timeoutMs + 500);
        loop.exec();
        timer.stop();

        if (timedOut && !reply->isFinished()) {
            reply->abort();
            lastError = QStringLiteral("request timed out");
            reply->deleteLater();
        } else {
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const auto netErr = reply->error();
            const QByteArray body = reply->readAll();
            reply->deleteLater();
            if (status == 200 && netErr == QNetworkReply::NoError) {
                if (err)
                    err->clear();
                return body;
            }
            lastError = status != 0 ? QStringLiteral("HTTP %1").arg(status)
                                    : (reply->errorString().isEmpty() ? QStringLiteral("network error") : reply->errorString());
            if (status != 0 && status < 500 && status != 429) {
                // A definitive client error: no point retrying.
                break;
            }
        }
        if (attempt < retries)
            QThread::msleep(500 * (attempt + 1));
    }
    if (err)
        *err = lastError;
    return {};
}

bool RegistryClient::ensureTrustedKey(QByteArray &key, QString &err)
{
    if (!m_key.isEmpty()) {
        key = m_key;
        return true;
    }

    // Trust on first use, then pin. An explicit override wins for testing.
    const QByteArray envKey = qgetenv("OMARCHY_PLUGIN_SIGNING_KEY");
    if (!envKey.isEmpty()) {
        const QByteArray raw = Verifier::fromBase64(QString::fromLatin1(envKey));
        if (raw.size() != 32) {
            err = QStringLiteral("OMARCHY_PLUGIN_SIGNING_KEY is not a 32-byte Ed25519 public key");
            return false;
        }
        m_key = raw;
        key = m_key;
        return true;
    }

    const QString keyFile = signingKeyPinPath(baseUrl());
    QFile f(keyFile);
    if (f.open(QIODevice::ReadOnly)) {
        const QByteArray raw = Verifier::fromBase64(QString::fromLatin1(f.readAll()));
        if (raw.size() == 32) {
            m_key = raw;
            key = m_key;
            return true;
        }
    }

    QString ferr;
    const QByteArray text = fetch(QUrl(baseUrl() + QStringLiteral("/signing-key.pub")), &ferr);
    const QByteArray raw = Verifier::fromBase64(QString::fromLatin1(text));
    if (raw.size() != 32) {
        err = QStringLiteral("cannot fetch the registry signing key: %1").arg(ferr.isEmpty() ? QStringLiteral("malformed") : ferr);
        return false;
    }
    QDir().mkpath(stateDir());
    QFile out(keyFile);
    if (out.open(QIODevice::WriteOnly)) {
        out.write(text.trimmed());
        out.close();
    }
    m_key = raw;
    key = m_key;
    log(QStringLiteral("trusting the registry signing key %1 (first use)").arg(Verifier::fingerprint(raw)));
    return true;
}

bool RegistryClient::fetchSigned(const QUrl &url, QByteArray &out, QString &err)
{
    QByteArray key;
    if (!ensureTrustedKey(key, err))
        return false;

    QString lastError = QStringLiteral("signature verification failed");
    for (int attempt = 0; attempt < 2; ++attempt) {
        QString ferr;
        const QByteArray raw = fetch(url, &ferr);
        if (raw.isEmpty()) {
            err = ferr.isEmpty() ? QStringLiteral("empty response") : ferr;
            return false;
        }

        // Read the (still unverified) generation to bust a cache entry holding a
        // signature from a different generation.
        qint64 generation = 0;
        QDateTime expiresAt;
        QJsonParseError pe{};
        QJsonObject head;
        const QJsonDocument doc = QJsonDocument::fromJson(raw, &pe);
        if (doc.isObject()) {
            head = doc.object();
        } else {
            const int nl = raw.indexOf('\n');
            const QJsonDocument line = QJsonDocument::fromJson(nl < 0 ? raw : raw.left(nl), &pe);
            if (line.isObject())
                head = line.object();
        }
        generation = head.value(QStringLiteral("generation")).toVariant().toLongLong();
        if (head.contains(QStringLiteral("expires_at")))
            expiresAt = QDateTime::fromString(head.value(QStringLiteral("expires_at")).toString(), Qt::ISODate);

        QString serr;
        const QByteArray sigText = fetch(sigUrl(url, generation), &serr);
        if (sigText.isEmpty()) {
            lastError = QStringLiteral("cannot fetch the signature: %1").arg(serr);
            continue;
        }
        const QByteArray sig = Verifier::fromBase64(QString::fromLatin1(sigText));
        if (!Verifier::ed25519(raw, sig, key)) {
            lastError = QStringLiteral("signature verification failed (%1)").arg(url.fileName());
            continue;
        }

        // Expiry: a signed file past expires_at means the mirror is stale or
        // the clock is wrong. Treat it as untrusted. 签名文件没有有效 expires_at
        // 也一律拒绝（fail closed），否则缺字段就能绕过过期检查。
        if (expiresAt.timeSpec() != Qt::UTC)
            expiresAt = expiresAt.toUTC();
        if (!expiresAt.isValid()) {
            err = QStringLiteral("%1 has no valid expires_at; refusing").arg(url.fileName());
            return false;
        }
        {
            const QDateTime now = QDateTime::currentDateTimeUtc();
            if (now > expiresAt) {
                err = QStringLiteral("%1 has expired (expires_at %2); refusing")
                          .arg(url.fileName(), expiresAt.toString(Qt::ISODate));
                return false;
            }
        }

        // Rollback protection: per-file monotonic generation.
        const QString stateFile = stateDir() + QStringLiteral("/generations.json");
        QJsonObject state = readJsonFile(stateFile);
        const QString keyName = url.toString(QUrl::RemoveQuery);
        const qint64 previous = state.value(keyName).toObject().value(QStringLiteral("generation")).toVariant().toLongLong();
        if (generation > 0 && previous > 0 && generation < previous) {
            err = QStringLiteral("%1 rolled back its generation (%2 < %3); refusing")
                      .arg(url.fileName()).arg(generation).arg(previous);
            return false;
        }
        if (generation > 0 && generation > previous) {
            QJsonObject entry;
            entry.insert(QStringLiteral("generation"), generation);
            entry.insert(QStringLiteral("sha256"), Verifier::sha256Hex(raw));
            state.insert(keyName, entry);
            writeJsonFile(stateFile, state);
        }

        out = raw;
        err.clear();
        return true;
    }
    err = lastError;
    return false;
}

bool RegistryClient::loadConfig(Config &cfg, QString &err)
{
    QByteArray raw;
    if (!fetchSigned(QUrl(baseUrl() + QStringLiteral("/config.json")), raw, err))
        return false;
    const QJsonObject o = QJsonDocument::fromJson(raw).object();
    cfg.api = o.value(QStringLiteral("api")).toString(baseUrl());
    cfg.dlTemplate = o.value(QStringLiteral("dl")).toString();
    cfg.indexTemplate = o.value(QStringLiteral("index")).toString();
    cfg.revocationsUrl = o.value(QStringLiteral("revocations")).toString();
    cfg.signingKeyUrl = o.value(QStringLiteral("signing_key")).toString();
    cfg.generation = o.value(QStringLiteral("generation")).toVariant().toLongLong();
    cfg.expiresAt = QDateTime::fromString(o.value(QStringLiteral("expires_at")).toString(), Qt::ISODate);
    if (cfg.dlTemplate.isEmpty() || cfg.indexTemplate.isEmpty()) {
        err = QStringLiteral("registry config.json is missing the dl/index templates");
        return false;
    }
    return true;
}

bool RegistryClient::indexVersions(const Config &cfg, const QString &publisher, const QString &name,
                                   QVector<Version> &versions, QString &err)
{
    QString tpl = cfg.indexTemplate;
    tpl.replace(QStringLiteral("{publisher}"), publisher).replace(QStringLiteral("{name}"), name);
    QByteArray raw;
    if (!fetchSigned(QUrl(tpl), raw, err))
        return false;

    const QList<QByteArray> lines = raw.split('\n');
    for (int i = 1; i < lines.size(); ++i) {
        const QByteArray &line = lines.at(i);
        if (line.trimmed().isEmpty())
            continue;
        const QJsonObject o = QJsonDocument::fromJson(line).object();
        if (o.isEmpty())
            continue;
        Version v;
        v.vers = o.value(QStringLiteral("vers")).toString();
        v.sha256 = o.value(QStringLiteral("sha256")).toString();
        v.size = o.value(QStringLiteral("size")).toVariant().toLongLong();
        v.license = o.value(QStringLiteral("license")).toString();
        v.minOmarchyVersion = o.value(QStringLiteral("minOmarchyVersion")).toString();
        v.yanked = o.value(QStringLiteral("yanked")).toBool();
        for (const QJsonValue &k : o.value(QStringLiteral("kinds")).toArray())
            v.kinds << k.toString();
        if (!v.vers.isEmpty())
            versions.push_back(v);
    }
    if (versions.isEmpty()) {
        err = QStringLiteral("no installable version in the index");
        return false;
    }
    return true;
}

bool RegistryClient::revocationsAllow(const Config &cfg, const QString &slug, const QString &vers, QString &err)
{
    if (cfg.revocationsUrl.isEmpty()) {
        err = QStringLiteral("the registry has no revocations URL; refusing to install (fail closed)");
        return false;
    }
    QByteArray raw;
    if (!fetchSigned(QUrl(cfg.revocationsUrl), raw, err)) {
        // A kill list we cannot fetch or verify blocks installs by design.
        err = QStringLiteral("revocation list failed verification; refusing to install: %1").arg(err);
        return false;
    }
    QJsonParseError pe{};
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &pe);
    if (!doc.isObject() || !doc.object().value(QStringLiteral("revocations")).isArray()) {
        // 签名正确但内容不是预期的吊销列表：同样 fail closed
        err = QStringLiteral("revocation list is malformed; refusing to install");
        return false;
    }
    const QJsonObject o = doc.object();
    for (const QJsonValue &rv : o.value(QStringLiteral("revocations")).toArray()) {
        const QJsonObject r = rv.toObject();
        const QString plugin = r.value(QStringLiteral("plugin")).toString();
        QString version = r.value(QStringLiteral("version")).toString();
        if (version.isEmpty())
            version = r.value(QStringLiteral("vers")).toString();
        QString dotted = slug;
        dotted.replace(QLatin1Char('/'), QLatin1Char('.'));
        const bool matchesPlugin = plugin == slug || plugin == dotted;
        if (!matchesPlugin)
            continue;
        if (version.isEmpty() || version == vers) {
            err = QStringLiteral("this plugin has been revoked: %1").arg(r.value(QStringLiteral("reason")).toString());
            return false;
        }
    }
    return true;
}

bool RegistryClient::selfCheck(const QString &publisher, const QString &name, QString &report, QString &err)
{
    Config cfg;
    if (!loadConfig(cfg, err))
        return false;
    QByteArray key;
    if (!ensureTrustedKey(key, err))
        return false;
    report += QStringLiteral("registry: %1\n").arg(baseUrl());
    report += QStringLiteral("config generation %1, expires %2\n")
                  .arg(cfg.generation)
                  .arg(cfg.expiresAt.toString(Qt::ISODate));
    report += QStringLiteral("pinned signing key %1\n").arg(Verifier::fingerprint(key));

    QVector<Version> versions;
    if (!indexVersions(cfg, publisher, name, versions, err))
        return false;
    report += QStringLiteral("index %1/%2: %3 version(s)\n").arg(publisher, name).arg(versions.size());
    for (const Version &v : versions)
        report += QStringLiteral("  %1 sha256 %2 size %3 yanked %4\n")
                      .arg(v.vers, v.sha256.left(12)).arg(v.size).arg(v.yanked ? QStringLiteral("yes") : QStringLiteral("no"));

    const Version &latest = versions.first();
    if (!revocationsAllow(cfg, publisher + QLatin1Char('/') + name, latest.vers, err))
        return false;
    report += QStringLiteral("revocation list verified: not revoked\n");
    return true;
}

bool RegistryClient::install(const QString &publisher, const QString &name, const QString &version,
                             QString &installedId, QString &err)
{
    if (!omarchyAvailable()) {
        err = QStringLiteral("omarchy command not found: installing is only possible on Omarchy (Arch Linux)");
        return false;
    }
    // publisher/name 会拼进 URL 和落盘路径，只接受注册表用的 slug 字符
    const auto slugOk = [](const QString &s) {
        if (s.isEmpty() || s == QLatin1String("."))
            return false;
        for (const QChar c : s) {
            if (!(c.isLetterOrNumber() || c == QLatin1Char('-') || c == QLatin1Char('_') || c == QLatin1Char('.')))
                return false;
        }
        return true;
    };
    if (!slugOk(publisher) || !slugOk(name)) {
        err = QStringLiteral("invalid plugin name: %1/%2").arg(publisher, name);
        return false;
    }

    Config cfg;
    if (!loadConfig(cfg, err))
        return false;

    QVector<Version> versions;
    if (!indexVersions(cfg, publisher, name, versions, err))
        return false;

    Version chosen;
    if (version.isEmpty()) {
        // 未指定版本：在所有未撤回的版本里选最高版本（QVersionNumber）。
        // 任一边解析不了就退回索引顺序（保持先出现的那个）。
        for (const Version &v : versions) {
            if (v.yanked)
                continue;
            if (chosen.vers.isEmpty() || versionIsNewer(v.vers, chosen.vers))
                chosen = v;
        }
        if (chosen.vers.isEmpty()) {
            err = QStringLiteral("no installable version (all are yanked)");
            return false;
        }
    } else {
        for (const Version &v : versions) {
            if (v.vers == version) {
                chosen = v;
                break;
            }
        }
        if (chosen.vers.isEmpty()) {
            err = QStringLiteral("version %1 is not in the index").arg(version);
            return false;
        }
    }
    if (chosen.yanked) {
        err = QStringLiteral("version %1 is yanked").arg(chosen.vers);
        return false;
    }

    const QString slug = publisher + QLatin1Char('/') + name;
    if (!revocationsAllow(cfg, slug, chosen.vers, err))
        return false;

    QString dl = cfg.dlTemplate;
    dl.replace(QStringLiteral("{publisher}"), publisher);
    dl.replace(QStringLiteral("{name}"), name);
    dl.replace(QStringLiteral("{version}"), chosen.vers);
    log(QStringLiteral("downloading %1").arg(dl));

    QString ferr;
    const QByteArray tarball = fetch(QUrl(dl), &ferr, 3, 60000);
    if (tarball.isEmpty()) {
        err = QStringLiteral("download failed: %1").arg(ferr);
        return false;
    }
    if (chosen.size > 0 && tarball.size() != chosen.size) {
        err = QStringLiteral("size mismatch (expected %1, got %2)").arg(chosen.size).arg(tarball.size());
        return false;
    }
    const QString sha = Verifier::sha256Hex(tarball);
    if (chosen.sha256.isEmpty() || sha.compare(chosen.sha256, Qt::CaseInsensitive) != 0) {
        err = QStringLiteral("sha256 mismatch");
        return false;
    }
    log(QStringLiteral("sha256 %1 verified").arg(sha.left(12)));

    QTemporaryDir tmp;
    if (!tmp.isValid()) {
        err = QStringLiteral("cannot create a temporary directory");
        return false;
    }
    const QString tarPath = tmp.path() + QStringLiteral("/plugin.tar.gz");
    {
        QFile f(tarPath);
        if (!f.open(QIODevice::WriteOnly) || f.write(tarball) != tarball.size()) {
            err = QStringLiteral("cannot write the temporary file");
            return false;
        }
    }
    QString scanErr;
    if (!scanTarEntries(tarPath, scanErr)) {
        err = scanErr;
        return false;
    }

    const QString extractDir = tmp.path() + QStringLiteral("/x");
    QDir().mkpath(extractDir);
    if (!runProcess(QStringLiteral("tar"), {QStringLiteral("-xzf"), tarPath, QStringLiteral("-C"), extractDir}, nullptr, 60000)) {
        err = QStringLiteral("extract failed");
        return false;
    }
    if (treeHasSymlink(extractDir)) {
        err = QStringLiteral("archive extracted a symlink; refusing");
        return false;
    }

    // manifest 通常在包根目录；若整个插件包在唯一的顶层目录里（tar 常见打包方式），
    // 则把那个目录当作插件根。
    QString pluginRoot = extractDir;
    if (!QFileInfo::exists(extractDir + QStringLiteral("/manifest.json"))) {
        const QDir ex(extractDir);
        const QStringList topDirs = ex.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden);
        const QStringList topFiles = ex.entryList(QDir::Files | QDir::Hidden | QDir::System);
        if (topDirs.size() == 1 && topFiles.isEmpty())
            pluginRoot = extractDir + QLatin1Char('/') + topDirs.first();
    }

    QFile mf(pluginRoot + QStringLiteral("/manifest.json"));
    if (!mf.open(QIODevice::ReadOnly)) {
        err = QStringLiteral("plugin has no manifest.json");
        return false;
    }
    const QJsonObject manifest = QJsonDocument::fromJson(mf.readAll()).object();
    mf.close();
    const QString id = manifest.value(QStringLiteral("id")).toString();
    const QString expectedId = publisher + QLatin1Char('.') + name;
    if (id.isEmpty()) {
        err = QStringLiteral("manifest has no id");
        return false;
    }
    if (id != expectedId) {
        err = QStringLiteral("manifest id mismatch (%1 != %2)").arg(id, expectedId);
        return false;
    }

    QByteArray vout;
    if (!runProcess(QStringLiteral("omarchy"), {QStringLiteral("plugin"), QStringLiteral("validate"), pluginRoot}, &vout, 20000)) {
        err = QStringLiteral("plugin validation failed: %1").arg(textOf(vout));
        return false;
    }
    log(QStringLiteral("omarchy plugin validate passed"));

    const QString target = pluginsDir() + QLatin1Char('/') + id;
    if (QFileInfo::exists(target)) {
        err = QStringLiteral("%1 is already installed (use update to upgrade)").arg(id);
        return false;
    }
    QDir().mkpath(pluginsDir());
    if (!copyTree(pluginRoot, target)) {
        QDir(target).removeRecursively();   // 不留半成品目录
        err = QStringLiteral("copying to %1 failed").arg(target);
        return false;
    }

    runProcess(QStringLiteral("omarchy-shell"), {QStringLiteral("shell"), QStringLiteral("rescanPlugins")}, nullptr, 10000);
    for (int attempt = 0; attempt < 40; ++attempt) {
        QByteArray listOut;
        if (runProcess(QStringLiteral("omarchy"), {QStringLiteral("plugin"), QStringLiteral("list"), QStringLiteral("--json")}, &listOut, 8000)) {
            const QJsonArray arr = QJsonDocument::fromJson(listOut).array();
            for (const QJsonValue &v : arr) {
                if (v.toObject().value(QStringLiteral("id")).toString() == id) {
                    QByteArray eout;
                    if (runProcess(QStringLiteral("omarchy"), {QStringLiteral("plugin"), QStringLiteral("enable"), id}, &eout, 15000)) {
                        log(QStringLiteral("enabled %1").arg(id));
                    } else {
                        log(QStringLiteral("warning: enabling failed: %1").arg(textOf(eout)));
                    }
                    runProcess(QStringLiteral("omarchy-shell"), {QStringLiteral("shell"), QStringLiteral("reloadPlugins")}, nullptr, 8000);
                    installedId = id;
                    return true;
                }
            }
        }
        QThread::msleep(50);
    }

    installedId = id;
    log(QStringLiteral("installed, but the shell has not discovered the plugin yet; enable it later with: omarchy plugin enable %1").arg(id));
    return true;
}
