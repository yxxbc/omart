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
#include <QUrl>
#include <QVersionNumber>
#include <QtConcurrent>

#include <algorithm>
#include <memory>

namespace {

// Http::getJson 的 tag（CatalogModel / RegistryModel 只认自己的 tag，不会串）。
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

// worker：把 wml-update 下载并校验好的归档装进当前安装目录（解包、smoke、原子替换两个二进制）。
UpdateService::AppApplyResult installFromArtifact(const QString &artifactPath, const QString &artifactName)
{
    UpdateService::AppApplyResult r;
    QString log;
    const QString destDir = QFileInfo(QCoreApplication::applicationFilePath()).absolutePath();
    const QString destExe = destDir + QStringLiteral("/omart");
    {
        QFile probe(destDir + QStringLiteral("/.omart-update-probe"));
        if (!probe.open(QIODevice::WriteOnly)) {
            r.error = QStringLiteral("%1 is not writable").arg(destDir);
            return r;
        }
        probe.close();
        probe.remove();
    }
    if (!QFileInfo::exists(artifactPath)) {
        r.error = QStringLiteral("the downloaded artifact is missing: %1").arg(artifactPath);
        return r;
    }
    QString tarOut;
    if (!runProc(QStringLiteral("tar"), {QStringLiteral("-tzf"), artifactPath}, {}, 60000, &tarOut)) {
        r.error = QStringLiteral("the artifact is not a tar.gz");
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
    const QTemporaryDir tmp;
    if (!tmp.isValid()) {
        r.error = QStringLiteral("cannot create a temporary directory");
        return r;
    }
    const QString extractDir = tmp.path() + QStringLiteral("/x");
    QDir().mkpath(extractDir);
    if (!runProc(QStringLiteral("tar"), {QStringLiteral("-xzf"), artifactPath, QStringLiteral("-C"), extractDir}, {}, 60000, &log)) {
        r.error = QStringLiteral("extract failed");
        r.log = log;
        return r;
    }
    QString newExe, newHelper, newWml;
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
        else if (base == QLatin1String("wml-update"))
            newWml = f;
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
    if (!newWml.isEmpty()) {
        // The sidecar travels with the bundle when the release ships it.
        const QString destWml = destDir + QStringLiteral("/wml-update");
        if (installFile(newWml, destWml, true))
            log += QStringLiteral("replaced %1\n").arg(destWml);
    }
    Q_UNUSED(artifactName)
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
}

UpdateService::~UpdateService()
{
    for (QProcess **p : {&m_wmlCheck, &m_wmlApply}) {
        if (*p) {
            (*p)->disconnect(this);
            if ((*p)->state() != QProcess::NotRunning) {
                (*p)->kill();
                (*p)->waitForFinished(1000);
            }
            (*p)->deleteLater();
            *p = nullptr;
        }
    }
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
    if (m_installKind == QLatin1String("standalone"))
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
    m.insert(QStringLiteral("wmlBinary"), wmlBinary());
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
    if (m_installKind == QLatin1String("standalone")) {
        startWmlApply();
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

QString UpdateService::wmlBinary() const
{
    const QString env = qEnvironmentVariable("OMART_WML_UPDATE").trimmed();
    if (!env.isEmpty())
        return env;
    const QString beside = QCoreApplication::applicationDirPath() + QStringLiteral("/wml-update");
    if (QFileInfo(beside).isExecutable())
        return beside;
    return QStandardPaths::findExecutable(QStringLiteral("wml-update"));
}

QStringList UpdateService::wmlArgs(const QString &configPath, const QString &command) const
{
    QStringList args{QStringLiteral("--config"), configPath, QStringLiteral("--json")};
    // 预览/测试用：在非 Linux 上假装目标平台（例如 linux:arm64），真机上不需要。
    const QString target = qEnvironmentVariable("OMART_WML_TARGET").trimmed();
    if (!target.isEmpty()) {
        const QStringList t = target.split(QLatin1Char(':'));
        if (t.size() == 2 && !t.at(0).isEmpty() && !t.at(1).isEmpty())
            args << QStringLiteral("--os") << t.at(0) << QStringLiteral("--arch") << t.at(1);
    }
    args << QStringLiteral("--current-version") << QCoreApplication::applicationVersion() << command;
    return args;
}

// 每次检查/更新前生成 updater.json（wmlUpdate 的配置）：安装方式、静态 manifest 源。
QString UpdateService::writeUpdaterJson() const
{
    const QString manifestUrl = m_settings ? m_settings->appUpdateFeed().trimmed() : QString();
    if (manifestUrl.isEmpty())
        return {};
    const QString dir = SettingsStore::configDir();
    QDir().mkpath(dir);
    const QString path = dir + QStringLiteral("/updater.json");

    QJsonObject install;
    if (m_installKind == QLatin1String("package")) {
        // 包管理器拥有安装：check 可以，update 会被 wml-update 以 package_managed 拒绝，
        // 由宿主改成启动 `omarchy update` 的终端。
        install.insert(QStringLiteral("type"), QStringLiteral("file"));
        install.insert(QStringLiteral("path"), QCoreApplication::applicationFilePath());
        install.insert(QStringLiteral("update_policy"), QStringLiteral("managed"));
        install.insert(QStringLiteral("manager"), QStringLiteral("omarchy"));
    } else {
        // 独立二进制：wml-update 负责下载/校验/状态，宿主自己解包替换。
        install.insert(QStringLiteral("type"), QStringLiteral("external"));
    }
    QJsonObject source;
    source.insert(QStringLiteral("type"), QStringLiteral("static"));
    source.insert(QStringLiteral("manifest_url"), manifestUrl);

    QJsonObject root;
    root.insert(QStringLiteral("schema_version"), 1);
    root.insert(QStringLiteral("app_id"), QStringLiteral("yxxbc.omart"));
    root.insert(QStringLiteral("channel"), QStringLiteral("stable"));
    root.insert(QStringLiteral("current_version"), QCoreApplication::applicationVersion());
    root.insert(QStringLiteral("source"), source);
    root.insert(QStringLiteral("install"), install);

    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return {};
    f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!f.commit())
        return {};
    return path;
}

void UpdateService::startWmlCheck()
{
    const QString bin = wmlBinary();
    if (bin.isEmpty()) {
        m_appPending = false;
        m_appUpdateAvailable = false;
        m_latestAppVersion.clear();
        m_appUpdateUrl.clear();
        m_appUpdateError = QStringLiteral("wml-update not found (build github.com/yxxbc/wmlUpdate, or set OMART_WML_UPDATE)");
        emit appUpdateChanged();
        maybeFinishCheck();
        return;
    }
    const QString cfg = writeUpdaterJson();
    if (cfg.isEmpty()) {
        m_appPending = false;
        m_appUpdateError = QStringLiteral("could not write updater.json");
        emit appUpdateChanged();
        maybeFinishCheck();
        return;
    }

    m_appPending = true;
    m_appUpdateAvailable = false;
    m_latestAppVersion.clear();
    m_appUpdateUrl.clear();
    m_appUpdateError.clear();

    auto *proc = new QProcess(this);
    m_wmlCheck = proc;
    proc->setProcessChannelMode(QProcess::SeparateChannels);
    proc->setProcessEnvironment([]() {
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0"));
        return env;
    }());

    auto handleLine = [this](const QByteArray &raw) {
        const QJsonObject ev = QJsonDocument::fromJson(raw).object();
        const QString type = ev.value(QStringLiteral("type")).toString();
        if (type == QLatin1String("result")) {
            const QJsonObject data = ev.value(QStringLiteral("data")).toObject();
            const QString status = data.value(QStringLiteral("status")).toString();
            if (status == QLatin1String("update_available")) {
                m_appUpdateAvailable = true;
                m_latestAppVersion = data.value(QStringLiteral("latest_version")).toString();
                m_appUpdateUrl = kFallbackReleasesUrl;
            } else {
                m_appUpdateAvailable = false;
                m_latestAppVersion.clear();
            }
        } else if (type == QLatin1String("error")) {
            const QJsonObject e = ev.value(QStringLiteral("error")).toObject();
            m_appUpdateError = QStringLiteral("Update check failed: %1").arg(e.value(QStringLiteral("message")).toString());
        }
    };
    auto pending = std::make_shared<QByteArray>();
    auto drain = [pending, handleLine](const QByteArray &chunk) {
        pending->append(chunk);
        int nl = -1;
        while ((nl = pending->indexOf('\n')) >= 0) {
            handleLine(pending->left(nl));
            pending->remove(0, nl + 1);
        }
    };
    connect(proc, &QProcess::readyReadStandardOutput, this, [proc, drain]() { drain(proc->readAllStandardOutput()); });
    connect(proc, &QProcess::finished, this, [this, proc, drain, pending](int code, QProcess::ExitStatus status) {
        drain(proc->readAllStandardOutput());
        if (!pending->trimmed().isEmpty())
            drain(QByteArray("\n"));
        if (m_wmlCheck == proc)
            m_wmlCheck = nullptr;
        proc->deleteLater();
        if (m_appUpdateError.isEmpty() && m_latestAppVersion.isEmpty() && (!m_appUpdateAvailable)
            && (status != QProcess::NormalExit || code != 0)) {
            m_appUpdateError = QStringLiteral("Update check failed: wml-update exited with code %1").arg(code);
        }
        m_appPending = false;
        emit appUpdateChanged();
        maybeFinishCheck();
    });
    connect(proc, &QProcess::errorOccurred, this, [this, proc](QProcess::ProcessError err) {
        if (err == QProcess::FailedToStart && proc == m_wmlCheck) {
            m_appUpdateError = QStringLiteral("Update check failed: could not start %1").arg(proc->program());
        }
    });
    proc->start(bin, wmlArgs(cfg, QStringLiteral("check")));
}

void UpdateService::startWmlApply()
{
    if (m_applying)
        return;
    m_applying = true;
    m_applyLog.clear();
    emit applyChanged();
    emit applyLogChanged();

    const QString bin = wmlBinary();
    if (bin.isEmpty()) {
        finishApply(false, QStringLiteral("wml-update not found"));
        return;
    }
    const QString cfg = writeUpdaterJson();
    if (cfg.isEmpty()) {
        finishApply(false, QStringLiteral("could not write updater.json"));
        return;
    }

    auto *proc = new QProcess(this);
    m_wmlApply = proc;
    proc->setProcessChannelMode(QProcess::SeparateChannels);
    proc->setProcessEnvironment([]() {
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0"));
        return env;
    }());

    auto *state = new QJsonObject();   // artifact_path / asset name / version / sha256 / wml error
    auto handleLine = [this, state](const QByteArray &raw) {
        const QJsonObject ev = QJsonDocument::fromJson(raw).object();
        const QString type = ev.value(QStringLiteral("type")).toString();
        if (type == QLatin1String("log") || type == QLatin1String("warning")) {
            const QString msg = ev.value(QStringLiteral("message")).toString();
            if (!msg.isEmpty())
                appendApplyLog(msg);
        } else if (type == QLatin1String("progress")) {
            const QVariant percent = ev.value(QStringLiteral("percent")).toVariant();
            if (percent.isValid() && ev.value(QStringLiteral("bytes")).toVariant().toLongLong() % (256 * 1024) < 1000)
                appendApplyLog(QStringLiteral("download %1%").arg(percent.toInt()));
        } else if (type == QLatin1String("result")) {
            const QJsonObject data = ev.value(QStringLiteral("data")).toObject();
            state->insert(QStringLiteral("status"), data.value(QStringLiteral("status")).toString());
            state->insert(QStringLiteral("artifact_path"), data.value(QStringLiteral("artifact_path")).toString());
            state->insert(QStringLiteral("latest_version"), data.value(QStringLiteral("latest_version")).toString());
            const QJsonObject asset = data.value(QStringLiteral("asset")).toObject();
            state->insert(QStringLiteral("asset_name"), asset.value(QStringLiteral("name")).toString());
            state->insert(QStringLiteral("sha256"), asset.value(QStringLiteral("sha256")).toString());
        } else if (type == QLatin1String("error")) {
            const QJsonObject e = ev.value(QStringLiteral("error")).toObject();
            state->insert(QStringLiteral("error_code"), e.value(QStringLiteral("code")).toString());
            state->insert(QStringLiteral("error"), e.value(QStringLiteral("message")).toString());
        }
    };
    auto pending = std::make_shared<QByteArray>();
    auto drain = [pending, handleLine](const QByteArray &chunk) {
        pending->append(chunk);
        int nl = -1;
        while ((nl = pending->indexOf('\n')) >= 0) {
            handleLine(pending->left(nl));
            pending->remove(0, nl + 1);
        }
    };
    connect(proc, &QProcess::readyReadStandardOutput, this, [proc, drain]() { drain(proc->readAllStandardOutput()); });
    connect(proc, &QProcess::finished, this, [this, proc, state, drain, pending, cfg, bin](int code, QProcess::ExitStatus status) {
        drain(proc->readAllStandardOutput());
        if (!pending->trimmed().isEmpty())
            drain(QByteArray("\n"));
        if (m_wmlApply == proc)
            m_wmlApply = nullptr;
        proc->deleteLater();

        const QString errCode = state->value(QStringLiteral("error_code")).toString();
        const QString errMsg = state->value(QStringLiteral("error")).toString();
        const QString artifactPath = state->value(QStringLiteral("artifact_path")).toString();
        const QString version = state->value(QStringLiteral("latest_version")).toString();
        const QString sha = state->value(QStringLiteral("sha256")).toString();
        const QString assetName = state->value(QStringLiteral("asset_name")).toString();
        delete state;

        if (errCode == QLatin1String("package_managed")) {
            // 包安装：wml-update 拒绝自更新 —— 按 Omarchy 的方式开终端跑 omarchy update。
            finishApply(false, QStringLiteral("managed by the omarchy package; use `omarchy update`"));
            return;
        }
        if (artifactPath.isEmpty()) {
            const QString msg = !errMsg.isEmpty() ? errMsg
                                : (status == QProcess::NormalExit && code == 0 ? QStringLiteral("wml-update returned no artifact")
                                                                               : QStringLiteral("wml-update exited with code %1").arg(code));
            finishApply(false, msg);
            return;
        }

        // 解包替换 + 记录 wml 状态在 worker 线程里做。
        auto *watcher = new QFutureWatcher<AppApplyResult>(this);
        m_applyWatcher = watcher;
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
        watcher->setFuture(QtConcurrent::run([bin, cfg, artifactPath, assetName, version, sha]() {
            AppApplyResult r = installFromArtifact(artifactPath, assetName);
            if (r.ok && !version.isEmpty()) {
                // 让 wml 记住外部安装完成（状态里的 installed_version 不再过时）。
                QString markArgs;
                QString out;
                const QStringList args{QStringLiteral("--config"), cfg, QStringLiteral("mark"),
                                       QStringLiteral("--version"), version,
                                       QStringLiteral("--sha256"), sha};
                if (runProc(bin, args, {}, 30000, &out))
                    r.log += QStringLiteral("marked %1 in wml-update state\n").arg(version);
                else
                    r.log += QStringLiteral("warning: wml-update mark failed: %1\n").arg(out.trimmed());
            }
            return r;
        }));
    });
    connect(proc, &QProcess::errorOccurred, this, [this, proc](QProcess::ProcessError err) {
        if (err == QProcess::FailedToStart && proc == m_wmlApply) {
            m_wmlApply = nullptr;
            finishApply(false, QStringLiteral("could not start %1").arg(proc->program()));
        }
    });
    proc->start(bin, wmlArgs(cfg, QStringLiteral("update")));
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
        // git 检出安装：自身更新看 origin 上有没有新提交，不走发布清单。
        startGitAppCheck();
        return;
    }
    const QString manifestUrl = m_settings ? m_settings->appUpdateFeed().trimmed() : QString();
    if (manifestUrl.isEmpty()) {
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
    if (!manifestUrl.startsWith(QStringLiteral("http://")) && !manifestUrl.startsWith(QStringLiteral("https://"))) {
        m_appPending = false;
        m_appUpdateAvailable = false;
        m_latestAppVersion.clear();
        m_appUpdateUrl.clear();
        m_appUpdateError = QStringLiteral("Update manifest URL must start with http:// or https://");
        emit appUpdateChanged();
        maybeFinishCheck();
        return;
    }
    startWmlCheck();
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
