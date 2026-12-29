#include "updateservice.h"

#include "http.h"
#include "installed.h"
#include "installer.h"
#include "settings.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QCryptographicHash>
#include <QDirIterator>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QVersionNumber>
#include <QtConcurrent>

#include <algorithm>

namespace {

// Http::getJson 的 tag（CatalogModel / RegistryModel 只认自己的 tag，不会串）。
const char kAppUpdateTag[] = "app-update";
const QString kFallbackReleasesUrl = QStringLiteral("https://github.com/yxxbc/omart/releases");

QString firstLine(const QString &text)
{
    const QString t = text.trimmed();
    const int nl = t.indexOf(QLatin1Char('\n'));
    return nl >= 0 ? t.left(nl).trimmed() : t;
}

// 只在 worker 线程里调用：阻塞地跑一个 git 子进程。
// GIT_TERMINAL_PROMPT=0：私有仓库/凭证过期时直接失败，不会卡在问密码上。
QString gitRun(const QString &git, const QStringList &args, int timeoutMs, bool *ok, QString *error)
{
    if (ok)
        *ok = false;
    QProcess p;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0"));
    p.setProcessEnvironment(env);
    p.setProcessChannelMode(QProcess::SeparateChannels);
    p.start(git, args);
    if (!p.waitForStarted(5000)) {
        if (error)
            *error = QStringLiteral("could not start git");
        return {};
    }
    if (!p.waitForFinished(timeoutMs)) {
        p.kill();
        p.waitForFinished(1000);
        if (error)
            *error = QStringLiteral("git timed out");
        return {};
    }
    const QString out = QString::fromUtf8(p.readAllStandardOutput()).trimmed();
    const QString err = QString::fromUtf8(p.readAllStandardError()).trimmed();
    if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0) {
        if (error)
            *error = err.isEmpty() ? QStringLiteral("git exited with code %1").arg(p.exitCode()) : err;
        return out;
    }
    if (ok)
        *ok = true;
    return out;
}

// "v0.3.0-beta" → 0.3.0（只取数字和点的前缀）；解析不了返回 null。
QVersionNumber parseVersionLoose(const QString &s)
{
    QString t = s.trimmed();
    if (t.startsWith(QLatin1Char('v')) || t.startsWith(QLatin1Char('V')))
        t = t.mid(1);
    qsizetype end = 0;
    while (end < t.size() && (t.at(end).isDigit() || t.at(end) == QLatin1Char('.')))
        ++end;
    if (end == 0)
        return {};
    return QVersionNumber::fromString(QStringView(t).left(end));
}

// 显示/比较用的版本串：去 v 前缀、去空白后面的东西；不像版本号就返回空。
QString normalizeVersionString(const QString &raw)
{
    QString t = raw.trimmed();
    if (t.startsWith(QLatin1Char('v')) || t.startsWith(QLatin1Char('V')))
        t = t.mid(1);
    for (int i = 0; i < t.size(); ++i) {
        if (t.at(i).isSpace()) {
            t.truncate(i);
            break;
        }
    }
    if (t.isEmpty() || parseVersionLoose(t).isNull())
        return {};
    return t;
}

// worker：扫 ~/.config/omarchy/plugins，逐个 git fetch + 比较 HEAD 与 FETCH_HEAD。
UpdateService::ScanResult scanPluginsForUpdates(const QStringList &skipIds)
{
    UpdateService::ScanResult res;
    const QDir pluginsDir(QDir::homePath() + QStringLiteral("/.config/omarchy/plugins"));
    if (!pluginsDir.exists())
        return res;

    const QString git = QStandardPaths::findExecutable(QStringLiteral("git"));
    QVector<QVariantMap> items;
    const QStringList entries = pluginsDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
    for (const QString &entry : entries) {
        const QString path = pluginsDir.filePath(entry);
        QString id = entry;
        QString name = entry;
        QString version;
        QFile manifest(path + QStringLiteral("/manifest.json"));
        if (manifest.open(QIODevice::ReadOnly)) {
            const QJsonObject o = QJsonDocument::fromJson(manifest.readAll()).object();
            const QString manifestId = o.value(QStringLiteral("id")).toString();
            if (!manifestId.isEmpty())
                id = manifestId;
            const QString manifestName = o.value(QStringLiteral("name")).toString();
            if (!manifestName.isEmpty())
                name = manifestName;
            version = o.value(QStringLiteral("version")).toString();
        }
        if (skipIds.contains(id) || skipIds.contains(entry))
            continue;   // 内置插件（omarchy.*）不参与更新

        QVariantMap m;
        m.insert(QStringLiteral("id"), id);
        m.insert(QStringLiteral("dirName"), entry);
        m.insert(QStringLiteral("name"), name);
        m.insert(QStringLiteral("version"), version);
        m.insert(QStringLiteral("dir"), path);
        const bool tracked = QFileInfo::exists(path + QStringLiteral("/.git"));
        m.insert(QStringLiteral("tracked"), tracked);
        m.insert(QStringLiteral("checked"), false);
        m.insert(QStringLiteral("available"), false);
        m.insert(QStringLiteral("localRev"), QString());
        m.insert(QStringLiteral("remoteRev"), QString());
        m.insert(QStringLiteral("error"), QString());

        if (tracked) {
            if (git.isEmpty()) {
                m.insert(QStringLiteral("error"), QStringLiteral("git not found in PATH"));
            } else {
                bool ok = false;
                QString err;
                gitRun(git, {QStringLiteral("-C"), path, QStringLiteral("fetch"), QStringLiteral("--quiet"),
                             QStringLiteral("origin"), QStringLiteral("HEAD")},
                       30000, &ok, &err);
                if (!ok) {
                    m.insert(QStringLiteral("error"), firstLine(err));
                } else {
                    bool localOk = false;
                    bool remoteOk = false;
                    QString localErr;
                    QString remoteErr;
                    const QString local = gitRun(git, {QStringLiteral("-C"), path, QStringLiteral("rev-parse"),
                                                       QStringLiteral("HEAD")},
                                                 5000, &localOk, &localErr);
                    const QString remote = gitRun(git, {QStringLiteral("-C"), path, QStringLiteral("rev-parse"),
                                                        QStringLiteral("FETCH_HEAD")},
                                                  5000, &remoteOk, &remoteErr);
                    if (localOk && remoteOk && !local.isEmpty() && !remote.isEmpty()) {
                        m.insert(QStringLiteral("localRev"), local);
                        m.insert(QStringLiteral("remoteRev"), remote);
                        m.insert(QStringLiteral("checked"), true);
                        m.insert(QStringLiteral("available"), local != remote);
                    } else {
                        m.insert(QStringLiteral("error"), firstLine(localOk ? remoteErr : localErr));
                    }
                }
            }
        }
        items.append(m);
    }
    // 有更新的排前面，其余按 id 排。
    std::stable_sort(items.begin(), items.end(), [](const QVariantMap &a, const QVariantMap &b) {
        const bool aAvailable = a.value(QStringLiteral("available")).toBool();
        const bool bAvailable = b.value(QStringLiteral("available")).toBool();
        if (aAvailable != bAvailable)
            return aAvailable;
        return a.value(QStringLiteral("id")).toString() < b.value(QStringLiteral("id")).toString();
    });
    for (const QVariantMap &m : items)
        res.plugins.append(m);
    return res;
}


// ---- 自身更新用的小工具（只在 worker 线程或一次性的检测里调用） ----

// 跑一个子进程并把 stdout+stderr 拼起来；返回是否正常退出且退出码 0。
bool runProc(const QString &program, const QStringList &args, const QString &cwd, int timeoutMs, QString *output)
{
    QProcess p;
    p.setProcessChannelMode(QProcess::MergedChannels);
    if (!cwd.isEmpty())
        p.setWorkingDirectory(cwd);
    p.start(program, args);
    if (!p.waitForStarted(5000)) {
        if (output)
            *output += QStringLiteral("could not start %1\n").arg(program);
        return false;
    }
    if (!p.waitForFinished(timeoutMs)) {
        p.kill();
        p.waitForFinished(1000);
        if (output)
            *output += QStringLiteral("%1 timed out\n").arg(program);
        return false;
    }
    const QString text = QString::fromUtf8(p.readAll()).trimmed();
    if (output && !text.isEmpty())
        *output += text + QLatin1Char('\n');
    return p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
}

// 阻塞 GET（worker 线程里用自己临时的 QNetworkAccessManager，不碰界面线程那个）。
QByteArray blockingGet(const QString &url, int timeoutMs, QString *error)
{
    QNetworkAccessManager nam;
    QNetworkRequest req{QUrl(url)};
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("omart/") + QCoreApplication::applicationVersion());
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(timeoutMs);
    QNetworkReply *reply = nam.get(req);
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
    if (timedOut && !reply->isFinished())
        reply->abort();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray body = reply->readAll();
    const QNetworkReply::NetworkError err = reply->error();
    const QString errString = reply->errorString();
    reply->deleteLater();
    if (status == 200 && err == QNetworkReply::NoError)
        return body;
    if (error)
        *error = status != 0 ? QStringLiteral("HTTP %1").arg(status) : (errString.isEmpty() ? QStringLiteral("network error") : errString);
    return {};
}

// 从发布 feed 的 assets 里挑当前平台能用的归档，再找它旁边的 .sha256 资产。
struct PickedAsset {
    QString name;
    QString url;
    QString shaUrl;
};

PickedAsset pickAsset(const QJsonArray &assets)
{
    struct A {
        QString name;
        QString url;
    };
    QVector<A> list;
    for (const QJsonValue &v : assets) {
        const QJsonObject o = v.toObject();
        const QString n = o.value(QStringLiteral("name")).toString();
        const QString u = o.value(QStringLiteral("browser_download_url")).toString();
        if (!n.isEmpty() && (u.startsWith(QStringLiteral("https://")) || u.startsWith(QStringLiteral("http://"))))
            list.push_back({n, u});
    }
    const QString arch = QSysInfo::currentCpuArchitecture(); // "arm64" / "x86_64"
    const bool arm = arch.contains(QStringLiteral("arm"), Qt::CaseInsensitive) || arch.contains(QStringLiteral("aarch64"));
    const QStringList archAliases = arm ? QStringList{QStringLiteral("aarch64"), QStringLiteral("arm64")}
                                        : QStringList{QStringLiteral("x86_64"), QStringLiteral("amd64"), QStringLiteral("x64")};

    PickedAsset out;
    A chosen;
    for (const A &a : list) {
        const QString n = a.name.toLower();
        if (n.endsWith(QStringLiteral(".sha256")) || n.endsWith(QStringLiteral(".sig")))
            continue;
        if (n.contains(QStringLiteral("linux")) && n.contains(QStringLiteral("omart"))) {
            for (const QString &al : archAliases) {
                if (n.contains(al)) {
                    chosen = a;
                    break;
                }
            }
        }
        if (!chosen.name.isEmpty())
            break;
    }
    if (chosen.name.isEmpty()) {
        for (const A &a : list) {
            const QString n = a.name.toLower();
            if (n.endsWith(QStringLiteral(".sha256")) || n.endsWith(QStringLiteral(".sig")))
                continue;
            for (const QString &al : archAliases) {
                if (n.contains(al) && (n.contains(QStringLiteral("linux")) || n.endsWith(QStringLiteral(".tar.gz")))) {
                    chosen = a;
                    break;
                }
            }
            if (!chosen.name.isEmpty())
                break;
        }
    }
    if (chosen.name.isEmpty())
        return out;
    out.name = chosen.name;
    out.url = chosen.url;
    for (const A &a : list) {
        if (a.name == chosen.name + QStringLiteral(".sha256")) {
            out.shaUrl = a.url;
            break;
        }
    }
    return out;
}

// worker：在 git 检出里 fetch origin，比较 HEAD 与 FETCH_HEAD。
UpdateService::GitAppCheckResult gitCheckApp(const QString &root)
{
    UpdateService::GitAppCheckResult r;
    const QString git = QStandardPaths::findExecutable(QStringLiteral("git"));
    if (git.isEmpty()) {
        r.error = QStringLiteral("git not found");
        return r;
    }
    QString err;
    bool ok = false;
    const QString remotes = gitRun(git, {QStringLiteral("-C"), root, QStringLiteral("remote")}, 5000, &ok, &err);
    if (!ok) {
        r.error = err;
        return r;
    }
    if (!remotes.split(QLatin1Char('\n')).contains(QStringLiteral("origin"))) {
        r.error = QStringLiteral("this checkout has no origin remote");
        return r;
    }
    gitRun(git, {QStringLiteral("-C"), root, QStringLiteral("fetch"), QStringLiteral("--quiet"), QStringLiteral("origin")}, 30000, &ok, &err);
    if (!ok) {
        r.error = err;
        return r;
    }
    const QString head = gitRun(git, {QStringLiteral("-C"), root, QStringLiteral("rev-parse"), QStringLiteral("HEAD")}, 5000, &ok, &err);
    if (!ok) {
        r.error = err;
        return r;
    }
    const QString remote = gitRun(git, {QStringLiteral("-C"), root, QStringLiteral("rev-parse"), QStringLiteral("FETCH_HEAD")}, 5000, &ok, &err);
    if (!ok) {
        r.error = err;
        return r;
    }
    QString web = gitRun(git, {QStringLiteral("-C"), root, QStringLiteral("remote"), QStringLiteral("get-url"), QStringLiteral("origin")}, 5000, &ok, &err).trimmed();
    if (web.startsWith(QStringLiteral("git@github.com:")))
        web = QStringLiteral("https://github.com/") + web.mid(15);
    if (web.endsWith(QStringLiteral(".git")))
        web.chop(4);
    if (!web.startsWith(QStringLiteral("https://")) && !web.startsWith(QStringLiteral("http://")))
        web.clear();
    r.ok = true;
    r.head = head;
    r.remote = remote;
    r.url = web.isEmpty() ? kFallbackReleasesUrl : web + QStringLiteral("/commit/") + remote;
    return r;
}

// worker：git 检出安装的自身更新 = 快进合并 + qmake/make 重建 + 准备重启。
UpdateService::AppApplyResult applyGitWorker(const QString &root)
{
    UpdateService::AppApplyResult r;
    QString log;
    const QString git = QStandardPaths::findExecutable(QStringLiteral("git"));
    if (git.isEmpty()) {
        r.error = QStringLiteral("git not found");
        return r;
    }
    QString err;
    bool ok = false;
    gitRun(git, {QStringLiteral("-C"), root, QStringLiteral("fetch"), QStringLiteral("--quiet"), QStringLiteral("origin")}, 60000, &ok, &err);
    if (!ok) {
        r.error = err;
        return r;
    }
    const QString merged = gitRun(git, {QStringLiteral("-C"), root, QStringLiteral("merge"), QStringLiteral("--ff-only"), QStringLiteral("FETCH_HEAD")}, 60000, &ok, &err);
    if (!ok) {
        r.error = err.isEmpty() ? QStringLiteral("merge failed") : err;
        return r;
    }
    log += QStringLiteral("$ git merge --ff-only FETCH_HEAD\n") + merged + QLatin1Char('\n');

    QString qmake = QStandardPaths::findExecutable(QStringLiteral("qmake6"));
    if (qmake.isEmpty())
        qmake = QStandardPaths::findExecutable(QStringLiteral("qmake"));
    if (qmake.isEmpty()) {
        r.error = QStringLiteral("qmake6/qmake not found");
        r.log = log;
        return r;
    }
    log += QStringLiteral("$ %1 omart.pro\n").arg(QFileInfo(qmake).fileName());
    if (!runProc(qmake, {QStringLiteral("omart.pro")}, root, 120000, &log)) {
        r.error = QStringLiteral("qmake failed");
        r.log = log;
        return r;
    }
    const QString make = QStandardPaths::findExecutable(QStringLiteral("make"));
    if (make.isEmpty()) {
        r.error = QStringLiteral("make not found");
        r.log = log;
        return r;
    }
    const QString jobs = QString::number(qMax(1, QThread::idealThreadCount()));
    log += QStringLiteral("$ make -j%1\n").arg(jobs);
    if (!runProc(make, {QStringLiteral("-j") + jobs}, root, 600000, &log)) {
        r.error = QStringLiteral("make failed");
        r.log = log.right(20000);
        return r;
    }
    const QString exe = root + QStringLiteral("/omart");
    if (!QFileInfo::exists(exe)) {
        r.error = QStringLiteral("build finished but %1 is missing").arg(exe);
        r.log = log.right(20000);
        return r;
    }
    log += QStringLiteral("rebuilt %1\n").arg(exe);
    r.ok = true;
    r.relaunch = true;
    r.log = log.right(20000);
    return r;
}

// worker：独立二进制安装的自身更新 = 下载资产 + 校验 sha256 + 解包 + smoke + 原子替换。
UpdateService::AppApplyResult applyStandaloneWorker(const QString &assetUrl, const QString &shaUrl, const QString &assetName)
{
    UpdateService::AppApplyResult r;
    QString log;
    const QString destDir = QFileInfo(QCoreApplication::applicationFilePath()).absolutePath();
    const QString destExe = destDir + QStringLiteral("/omart");
    // 目标目录必须可写（写个探测文件试试）。
    {
        QFile probe(destDir + QStringLiteral("/.omart-update-probe"));
        if (!probe.open(QIODevice::WriteOnly)) {
            r.error = QStringLiteral("%1 is not writable").arg(destDir);
            return r;
        }
        probe.close();
        probe.remove();
    }
    QString err;
    log += QStringLiteral("$ download %1\n").arg(assetName.isEmpty() ? assetUrl : assetName);
    const QByteArray blob = blockingGet(assetUrl, 120000, &err);
    if (blob.isEmpty()) {
        r.error = QStringLiteral("download failed: %1").arg(err);
        r.log = log;
        return r;
    }
    if (!shaUrl.isEmpty()) {
        const QByteArray shaText = blockingGet(shaUrl, 30000, &err);
        if (shaText.isEmpty()) {
            r.error = QStringLiteral("cannot fetch the checksum: %1").arg(err);
            r.log = log;
            return r;
        }
        const QString text = QString::fromLatin1(shaText).trimmed();
        const QRegularExpression hex(QStringLiteral("\\b[0-9a-fA-F]{64}\\b"));
        const auto m = hex.match(text);
        if (!m.hasMatch()) {
            r.error = QStringLiteral("checksum file has no sha256");
            r.log = log;
            return r;
        }
        const QString got = QString::fromLatin1(QCryptographicHash::hash(blob, QCryptographicHash::Sha256).toHex());
        if (got.compare(m.captured(0), Qt::CaseInsensitive) != 0) {
            r.error = QStringLiteral("sha256 mismatch: expected %1, got %2").arg(m.captured(0), got);
            r.log = log;
            return r;
        }
        log += QStringLiteral("sha256 %1 verified\n").arg(got.left(12));
    } else {
        log += QStringLiteral("warning: no .sha256 asset to check against\n");
    }

    const QTemporaryDir tmp;
    if (!tmp.isValid()) {
        r.error = QStringLiteral("cannot create a temporary directory");
        return r;
    }
    const QString assetPath = tmp.path() + QStringLiteral("/") + (assetName.isEmpty() ? QStringLiteral("update.tar.gz") : assetName);
    {
        QFile f(assetPath);
        if (!f.open(QIODevice::WriteOnly) || f.write(blob) != blob.size()) {
            r.error = QStringLiteral("cannot write the downloaded file");
            return r;
        }
    }
    // 列表检查：拒绝绝对路径与 ".."，只接受普通文件/目录。
    const QString listing = QString::fromUtf8(blob); // unused for tar; real listing below
    Q_UNUSED(listing)
    QString tarOut;
    if (!runProc(QStringLiteral("tar"), {QStringLiteral("-tzf"), assetPath}, {}, 60000, &tarOut)) {
        r.error = QStringLiteral("downloaded file is not a tar.gz");
        r.log = log;
        return r;
    }
    for (const QString &line : tarOut.split(QLatin1Char('\n'))) {
        const QString n = line.trimmed();
        if (n.startsWith(QLatin1Char('/')) || n.contains(QStringLiteral(".."))) {
            r.error = QStringLiteral("archive contains an unsafe path: %1").arg(n);
            return r;
        }
    }
    const QString extractDir = tmp.path() + QStringLiteral("/x");
    QDir().mkpath(extractDir);
    if (!runProc(QStringLiteral("tar"), {QStringLiteral("-xzf"), assetPath, QStringLiteral("-C"), extractDir}, {}, 60000, &log)) {
        r.error = QStringLiteral("extract failed");
        r.log = log;
        return r;
    }
    // 在解出来的树里找 omart / omart-catalog（最多三层）。
    QString newExe, newHelper;
    QDirIterator it(extractDir, QDir::Files | QDir::Executable | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString f = it.next();
        const QString base = QFileInfo(f).fileName();
        const int depth = QDir(extractDir).relativeFilePath(f).count(QLatin1Char('/'));
        if (depth > 3)
            continue;
        if (base == QLatin1String("omart"))
            newExe = f;
        else if (base == QLatin1String("omart-catalog"))
            newHelper = f;
    }
    if (newExe.isEmpty()) {
        r.error = QStringLiteral("archive has no omart binary");
        r.log = log;
        return r;
    }
    QString versionOut;
    if (!runProc(newExe, {QStringLiteral("--version")}, {}, 15000, &versionOut)) {
        r.error = QStringLiteral("the downloaded binary does not run: %1").arg(versionOut.trimmed());
        r.log = log;
        return r;
    }
    r.newVersion = versionOut.trimmed();

    auto installFile = [&](const QString &src, const QString &dst, bool executable) -> bool {
        QFile in(src);
        if (!in.open(QIODevice::ReadOnly))
            return false;
        const QByteArray bytes = in.readAll();
        QSaveFile out(dst);
        out.setDirectWriteFallback(false);
        if (!out.open(QIODevice::WriteOnly))
            return false;
        if (out.write(bytes) != bytes.size()) {
            out.cancelWriting();
            return false;
        }
        if (!out.commit())
            return false;
        if (executable) {
            QFile::setPermissions(dst, QFile::permissions(dst) | QFileDevice::ExeOwner | QFileDevice::ExeGroup | QFileDevice::ExeOther
                                                     | QFileDevice::ReadOwner | QFileDevice::ReadGroup | QFileDevice::ReadOther);
        }
        return true;
    };
    if (!installFile(newExe, destExe, true)) {
        r.error = QStringLiteral("could not replace %1").arg(destExe);
        r.log = log;
        return r;
    }
    log += QStringLiteral("replaced %1\n").arg(destExe);
    if (!newHelper.isEmpty()) {
        const QString destHelper = destDir + QStringLiteral("/omart-catalog");
        if (installFile(newHelper, destHelper, true))
            log += QStringLiteral("replaced %1\n").arg(destHelper);
    }
    r.ok = true;
    r.relaunch = true;
    r.log = log;
    return r;
}

} // namespace

UpdateService::UpdateService(InstalledService *installed, Installer *installer, SettingsStore *settings, Http *http,
                             QObject *parent)
    : QObject(parent)
    , m_installed(installed)
    , m_installer(installer)
    , m_settings(settings)
    , m_http(http)
{
    detectInstall();
    connect(m_installer, &Installer::finished, this, &UpdateService::onInstallerFinished);
    connect(m_http, &Http::got, this, [this](const QString &tag, const QByteArray &body) {
        if (tag != QLatin1String(kAppUpdateTag) || !m_appPending)
            return;
        m_appPending = false;
        parseAppFeed(body);
        maybeFinishCheck();
    });
    connect(m_http, &Http::failed, this, [this](const QString &tag, const QString &error) {
        if (tag != QLatin1String(kAppUpdateTag) || !m_appPending)
            return;
        m_appPending = false;
        m_appUpdateAvailable = false;
        m_latestAppVersion.clear();
        m_appUpdateUrl.clear();
        m_appUpdateError = QStringLiteral("Update check failed: %1").arg(error);
        emit appUpdateChanged();
        maybeFinishCheck();
    });
}

UpdateService::~UpdateService()
{
    for (QFutureWatcherBase **w : {&m_scanWatcher, &m_gitCheckWatcher, &m_applyWatcher}) {
        if (*w) {
            (*w)->disconnect(this);
            (*w)->deleteLater();
            *w = nullptr;
        }
    }
}

int UpdateService::pluginUpdatesCount() const
{
    int n = 0;
    for (const QVariant &v : m_pluginUpdates) {
        const QVariantMap m = v.toMap();
        if (m.value(QStringLiteral("available")).toBool() && m.value(QStringLiteral("tracked")).toBool())
            ++n;
    }
    return n;
}

QString UpdateService::currentAppVersion() const
{
    return QCoreApplication::applicationVersion();
}


void UpdateService::detectInstall()
{
    const QString exe = QFileInfo(QCoreApplication::applicationFilePath()).canonicalFilePath();
    if (exe.isEmpty())
        return;

    // 1) 包管理器（pacman）拥有这个可执行文件 → 包安装。更新交给 omarchy update。
    const QString pacman = QStandardPaths::findExecutable(QStringLiteral("pacman"));
    if (!pacman.isEmpty()) {
        QProcess p;
        p.start(pacman, {QStringLiteral("-Qqo"), exe});
        if (p.waitForFinished(1500) && p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0) {
            const QString out = QString::fromUtf8(p.readAllStandardOutput()).trimmed();
            if (!out.isEmpty()) {
                m_installKind = QStringLiteral("package");
                m_installOwner = out.section(QLatin1Char(' '), 0, 0);
                emit installInfoChanged();
                return;
            }
        }
    }

    // 2) git 检出：可执行文件所在目录（或往上两级）有 .git → 自身更新 = pull + 重建 + 重启。
    QString dir = QFileInfo(exe).absolutePath();
    for (int i = 0; i < 3 && !dir.isEmpty() && dir != QLatin1String("/"); ++i) {
        if (QFileInfo::exists(dir + QStringLiteral("/.git"))) {
            m_installKind = QStringLiteral("git");
            m_installOwner = dir;
            emit installInfoChanged();
            return;
        }
        dir = QFileInfo(dir).absolutePath();
    }

    // 3) 其他：独立二进制（能下载 release 资产就自己换，否则只能打开发布页）。
    m_installKind = QStringLiteral("standalone");
    m_installOwner = QFileInfo(exe).absolutePath();
    emit installInfoChanged();
}

QString UpdateService::applyAction() const
{
    if (m_installKind == QLatin1String("package"))
        return QStringLiteral("Update via omarchy update");
    if (m_installKind == QLatin1String("git"))
        return QStringLiteral("Pull & rebuild");
    if (m_installKind == QLatin1String("standalone") && !m_assetUrl.isEmpty())
        return QStringLiteral("Install update");
    return QStringLiteral("Open release page");
}

QVariantMap UpdateService::appUpdateInfo() const
{
    QVariantMap m;
    m.insert(QStringLiteral("version"), QCoreApplication::applicationVersion());
    m.insert(QStringLiteral("installKind"), m_installKind);
    m.insert(QStringLiteral("installOwner"), m_installOwner);
    m.insert(QStringLiteral("latest"), m_latestAppVersion);
    m.insert(QStringLiteral("available"), m_appUpdateAvailable);
    m.insert(QStringLiteral("url"), m_appUpdateUrl);
    m.insert(QStringLiteral("asset"), m_assetName);
    m.insert(QStringLiteral("assetUrl"), m_assetUrl);
    m.insert(QStringLiteral("action"), applyAction());
    m.insert(QStringLiteral("error"), m_appUpdateError);
    return m;
}

void UpdateService::startGitAppCheck()
{
    m_appPending = true;
    auto *watcher = new QFutureWatcher<GitAppCheckResult>(this);
    m_gitCheckWatcher = watcher;
    const QString root = m_installOwner;
    connect(watcher, &QFutureWatcher<GitAppCheckResult>::finished, this, [this, watcher]() {
        const GitAppCheckResult r = watcher->result();
        watcher->deleteLater();
        if (m_gitCheckWatcher == watcher)
            m_gitCheckWatcher = nullptr;
        m_appPending = false;
        if (!r.ok) {
            m_appUpdateAvailable = false;
            m_latestAppVersion.clear();
            m_appUpdateUrl.clear();
            m_appUpdateError = QStringLiteral("Update check failed: %1").arg(r.error);
        } else {
            m_appUpdateError.clear();
            m_latestAppVersion = r.remote.left(7);
            m_appUpdateAvailable = r.head != r.remote;
            m_appUpdateUrl = r.url;
        }
        emit appUpdateChanged();
        maybeFinishCheck();
    });
    watcher->setFuture(QtConcurrent::run([root]() { return gitCheckApp(root); }));
}

void UpdateService::appendApplyLog(const QString &line)
{
    const QString l = line.trimmed();
    if (l.isEmpty())
        return;
    m_applyLog += l;
    if (!m_applyLog.endsWith(QLatin1Char('\n')))
        m_applyLog += QLatin1Char('\n');
    if (m_applyLog.size() > 20000)
        m_applyLog = m_applyLog.right(20000);
    emit applyLogChanged();
}

void UpdateService::finishApply(bool ok, const QString &message)
{
    m_applying = false;
    appendApplyLog(ok ? QStringLiteral("Done.") : (QStringLiteral("error: ") + message));
    emit applyChanged();
    emit applyFinished(ok, message);
}

void UpdateService::relaunch()
{
    if (!qEnvironmentVariableIsEmpty("OMART_NO_RELAUNCH"))
        return;
    const QString exe = QFileInfo(QCoreApplication::applicationFilePath()).absolutePath() + QStringLiteral("/omart");
    QProcess::startDetached(exe, QStringList{});
    QCoreApplication::quit();
}

void UpdateService::restartApp()
{
    relaunch();
}

void UpdateService::applyAppUpdate()
{
    if (m_applying)
        return;
    if (m_installKind == QLatin1String("package")) {
        applyPackageUpdate();
        return;
    }
    if (m_installKind == QLatin1String("git")) {
        applyGitUpdate();
        return;
    }
    if (m_installKind == QLatin1String("standalone") && !m_assetUrl.isEmpty()) {
        applyStandaloneUpdate();
        return;
    }
    // 没有能自动执行的路径：打开发布页。
    if (m_settings && !m_appUpdateUrl.isEmpty()) {
        const bool ok = m_settings->openUrl(m_appUpdateUrl);
        emit applyFinished(ok, ok ? QString() : QStringLiteral("could not open the release page"));
    }
}

void UpdateService::applyPackageUpdate()
{
    m_applying = true;
    m_applyLog.clear();
    emit applyChanged();
    emit applyLogChanged();
    const QString launcher = QStandardPaths::findExecutable(QStringLiteral("omarchy-launch-floating-terminal-with-presentation"));
    if (launcher.isEmpty()) {
        finishApply(false, QStringLiteral("omarchy update launcher not found (run `omarchy update` yourself)"));
        return;
    }
    appendApplyLog(QStringLiteral("$ omarchy-launch-floating-terminal-with-presentation omarchy-update"));
    const bool started = QProcess::startDetached(launcher, {QStringLiteral("omarchy-update")});
    if (!started) {
        finishApply(false, QStringLiteral("could not start omarchy update"));
        return;
    }
    appendApplyLog(QStringLiteral("omarchy update is running in a terminal window; restart omart when it finishes."));
    finishApply(true, QString());
}

void UpdateService::applyGitUpdate()
{
    m_applying = true;
    m_applyLog.clear();
    emit applyChanged();
    emit applyLogChanged();
    auto *watcher = new QFutureWatcher<AppApplyResult>(this);
    m_applyWatcher = watcher;
    const QString root = m_installOwner;
    connect(watcher, &QFutureWatcher<AppApplyResult>::finished, this, [this, watcher]() {
        const AppApplyResult r = watcher->result();
        watcher->deleteLater();
        if (m_applyWatcher == watcher)
            m_applyWatcher = nullptr;
        if (!r.log.isEmpty())
            appendApplyLog(r.log);
        if (r.ok) {
            m_appUpdateAvailable = false;
            m_latestAppVersion.clear();
            emit appUpdateChanged();
        }
        finishApply(r.ok, r.error);
        if (r.ok && r.relaunch)
            relaunch();
    });
    watcher->setFuture(QtConcurrent::run([root]() { return applyGitWorker(root); }));
}

void UpdateService::applyStandaloneUpdate()
{
    m_applying = true;
    m_applyLog.clear();
    emit applyChanged();
    emit applyLogChanged();
    auto *watcher = new QFutureWatcher<AppApplyResult>(this);
    m_applyWatcher = watcher;
    const QString assetUrl = m_assetUrl;
    const QString shaUrl = m_assetShaUrl;
    const QString assetName = m_assetName;
    connect(watcher, &QFutureWatcher<AppApplyResult>::finished, this, [this, watcher]() {
        const AppApplyResult r = watcher->result();
        watcher->deleteLater();
        if (m_applyWatcher == watcher)
            m_applyWatcher = nullptr;
        if (!r.log.isEmpty())
            appendApplyLog(r.log);
        if (r.ok) {
            m_appUpdateAvailable = false;
            m_latestAppVersion.clear();
            emit appUpdateChanged();
        }
        finishApply(r.ok, r.error);
        if (r.ok && r.relaunch)
            relaunch();
    });
    watcher->setFuture(QtConcurrent::run([assetUrl, shaUrl, assetName]() {
        return applyStandaloneWorker(assetUrl, shaUrl, assetName);
    }));
}

bool UpdateService::versionIsNewer(const QString &candidate, const QString &current)
{
    const QVersionNumber c = parseVersionLoose(candidate);
    if (c.isNull())
        return false;
    const QVersionNumber k = parseVersionLoose(current);
    if (k.isNull())
        return true;
    return QVersionNumber::compare(c, k) > 0;
}

void UpdateService::checkNow()
{
    if (m_checking)
        return;
    m_checking = true;
    m_error.clear();
    emit stateChanged();
    startPluginScan();
    startAppCheck();
}

void UpdateService::startPluginScan()
{
    m_scanPending = true;
    QStringList skip;
    if (m_installed) {
        for (const QVariant &v : m_installed->plugins()) {
            const QVariantMap m = v.toMap();
            if (m.value(QStringLiteral("firstParty")).toBool())
                skip << m.value(QStringLiteral("id")).toString();
        }
    }
    auto *watcher = new QFutureWatcher<ScanResult>(this);
    m_scanWatcher = watcher;
    connect(watcher, &QFutureWatcher<ScanResult>::finished, this, [this, watcher]() {
        const ScanResult r = watcher->result();
        watcher->deleteLater();
        if (m_scanWatcher == watcher)
            m_scanWatcher = nullptr;
        m_scanPending = false;
        m_pluginUpdates = r.plugins;
        m_error = r.error;
        emit pluginUpdatesChanged();
        emit stateChanged();
        maybeFinishCheck();
    });
    watcher->setFuture(QtConcurrent::run([skip]() { return scanPluginsForUpdates(skip); }));
}

void UpdateService::startAppCheck()
{
    if (m_installKind == QLatin1String("git")) {
        // git 检出安装：自身更新看 origin 上有没有新提交，不走 release feed。
        startGitAppCheck();
        return;
    }
    const QString feed = m_settings ? m_settings->appUpdateFeed().trimmed() : QString();
    m_assetName.clear();
    m_assetUrl.clear();
    m_assetShaUrl.clear();
    if (feed.isEmpty()) {
        // 空 = 跳过 app 更新检查。
        m_appPending = false;
        m_appUpdateAvailable = false;
        m_latestAppVersion.clear();
        m_appUpdateUrl.clear();
        m_appUpdateError.clear();
        emit appUpdateChanged();
        maybeFinishCheck();
        return;
    }
    if (!feed.startsWith(QStringLiteral("http://")) && !feed.startsWith(QStringLiteral("https://"))) {
        m_appPending = false;
        m_appUpdateAvailable = false;
        m_latestAppVersion.clear();
        m_appUpdateUrl.clear();
        m_appUpdateError = QStringLiteral("Update feed URL must start with http:// or https://");
        emit appUpdateChanged();
        maybeFinishCheck();
        return;
    }
    m_appPending = true;
    m_http->getJson(feed, QString::fromLatin1(kAppUpdateTag));
}

void UpdateService::parseAppFeed(const QByteArray &body)
{
    QString raw;
    QString url;
    const QJsonDocument doc = QJsonDocument::fromJson(body);
    if (doc.isObject()) {
        // GitHub releases API：{ "tag_name": "v0.3.0", "html_url": "…/releases/tag/v0.3.0" }
        const QJsonObject o = doc.object();
        raw = o.value(QStringLiteral("tag_name")).toString();
        if (raw.trimmed().isEmpty())
            raw = o.value(QStringLiteral("version")).toString();
        if (raw.trimmed().isEmpty())
            raw = o.value(QStringLiteral("name")).toString();
        url = o.value(QStringLiteral("html_url")).toString();
    }
    if (raw.trimmed().isEmpty()) {
        // 纯文本版本文件（feed 以 .txt 结尾）：第一条非空、非注释的行，例如 "v0.3.0"。
        const QString text = QString::fromUtf8(body);
        const QStringList lines = text.split(QLatin1Char('\n'));
        for (const QString &line : lines) {
            const QString t = line.trimmed();
            if (t.isEmpty() || t.startsWith(QLatin1Char('#')))
                continue;
            if (t.startsWith(QLatin1Char('{')))
                break;   // 是 JSON 但不是我们认识的字段：下面的空版本会报格式错
            raw = t;
            break;
        }
    }
    const QString latest = normalizeVersionString(raw);
    if (latest.isEmpty()) {
        m_appUpdateAvailable = false;
        m_latestAppVersion.clear();
        m_appUpdateUrl.clear();
        m_appUpdateError = QStringLiteral("Update feed did not contain a recognisable version");
        emit appUpdateChanged();
        return;
    }
    m_appUpdateError.clear();
    m_latestAppVersion = latest;
    m_appUpdateAvailable = versionIsNewer(latest, QCoreApplication::applicationVersion());
    m_appUpdateUrl = (url.startsWith(QStringLiteral("http://")) || url.startsWith(QStringLiteral("https://")))
        ? url
        : kFallbackReleasesUrl;
    // 独立二进制安装：从 assets 里挑当前平台的归档和它旁边的 .sha256。
    m_assetName.clear();
    m_assetUrl.clear();
    m_assetShaUrl.clear();
    if (doc.isObject()) {
        const PickedAsset a = pickAsset(doc.object().value(QStringLiteral("assets")).toArray());
        m_assetName = a.name;
        m_assetUrl = a.url;
        m_assetShaUrl = a.shaUrl;
    }
    emit appUpdateChanged();
}

void UpdateService::maybeFinishCheck()
{
    if (!m_checking || m_scanPending || m_appPending)
        return;
    m_checking = false;
    m_lastChecked = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm"));
    emit stateChanged();
    emit checkFinished();
}

void UpdateService::updatePlugin(const QString &id)
{
    if (m_updating || id.isEmpty())
        return;
    m_updateOk = 0;
    m_updateFail = 0;
    m_updateDone = 0;
    m_updateTotal = 1;
    m_updateQueue = QStringList{id};
    m_updateCurrent.clear();
    m_updating = true;
    startNextUpdate();
}

void UpdateService::updateAll()
{
    if (m_updating)
        return;
    QStringList ids;
    for (const QVariant &v : m_pluginUpdates) {
        const QVariantMap m = v.toMap();
        if (m.value(QStringLiteral("available")).toBool() && m.value(QStringLiteral("tracked")).toBool())
            ids << m.value(QStringLiteral("id")).toString();
    }
    ids.removeDuplicates();
    m_updateOk = 0;
    m_updateFail = 0;
    m_updateDone = 0;
    m_updateTotal = int(ids.size());
    m_updateQueue = ids;
    m_updateCurrent.clear();
    if (ids.isEmpty()) {
        m_updating = false;
        emit updatesFinished(0, 0);
        return;
    }
    m_updating = true;
    startNextUpdate();
}

void UpdateService::startNextUpdate()
{
    if (m_updateQueue.isEmpty()) {
        m_updating = false;
        m_updateCurrent.clear();
        emit updateProgressChanged();
        emit updatesFinished(m_updateOk, m_updateFail);
        return;
    }
    m_updateCurrent = m_updateQueue.takeFirst();
    emit updateProgressChanged();
    // Installer 在发 finished 之前已经清掉 busy，所以这里可以连着发下一个。
    m_installer->updatePlugin(m_updateCurrent);
}

void UpdateService::markPluginUpdated(const QString &id)
{
    QVariantList list = m_pluginUpdates;
    bool touched = false;
    for (int i = 0; i < list.size(); ++i) {
        QVariantMap m = list.at(i).toMap();
        if (m.value(QStringLiteral("id")).toString() != id)
            continue;
        m.insert(QStringLiteral("available"), false);
        m.insert(QStringLiteral("checked"), true);
        m.insert(QStringLiteral("localRev"), m.value(QStringLiteral("remoteRev")));
        list[i] = m;
        touched = true;
        break;
    }
    if (touched) {
        m_pluginUpdates = list;
        emit pluginUpdatesChanged();
    }
}

void UpdateService::onInstallerFinished(const QString &id, bool ok, const QString &message)
{
    Q_UNUSED(message)
    if (!m_updating || id != m_updateCurrent)
        return;
    ++m_updateDone;
    if (ok) {
        ++m_updateOk;
        markPluginUpdated(id);
    } else {
        ++m_updateFail;
    }
    emit updateProgressChanged();
    startNextUpdate();
}
