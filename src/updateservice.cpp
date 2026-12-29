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
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QStandardPaths>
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

} // namespace

UpdateService::UpdateService(InstalledService *installed, Installer *installer, SettingsStore *settings, Http *http,
                             QObject *parent)
    : QObject(parent)
    , m_installed(installed)
    , m_installer(installer)
    , m_settings(settings)
    , m_http(http)
{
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
    if (m_scanWatcher) {
        m_scanWatcher->disconnect(this);
        m_scanWatcher->deleteLater();
        m_scanWatcher = nullptr;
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
    const QString feed = m_settings ? m_settings->appUpdateFeed().trimmed() : QString();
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
