#include "settings.h"

#include "cataloghelper.h"
#include "catalogmodel.h"
#include "http.h"
#include "registry.h"
#include "registryclient.h"
#include "verifier.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QtConcurrent>

namespace {

// 不走 GitHub API：直接用 GitHub Releases 的稳定链接指向「最新 release 里的静态 manifest 资产」
// （releases/latest/download/…，无速率限制、无需鉴权，也没有 raw.githubusercontent 这类域名问题）。
// 自身更新的检查/下载/校验/状态都由 wml-update（github.com/yxxbc/wmlUpdate）按这份清单完成。
const QString kDefaultAppUpdateFeed =
    QStringLiteral("https://github.com/yxxbc/omart/releases/latest/download/manifest.json");

QString normalizeThemeMode(const QString &mode)
{
    const QString m = mode.trimmed().toLower();
    if (m == QLatin1String("dark") || m == QLatin1String("light"))
        return m;
    return QStringLiteral("auto");
}

int clampRadius(int v)
{
    if (v < 0)
        return -1;
    return qMin(v, 24);
}

int clampTextSize(int v)
{
    if (v <= 0)
        return -1;
    return qBound(9, v, 32);
}

// 目录里所有普通文件的大小之和（在 worker 线程里调用，可能几百个文件）。
qint64 directorySize(const QString &path)
{
    qint64 total = 0;
    QDirIterator it(path, QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        total += it.fileInfo().size();
    }
    return total;
}

} // namespace

SettingsStore::SettingsStore(QObject *parent)
    : QObject(parent)
    , m_appUpdateFeed(kDefaultAppUpdateFeed)
{
    load();
}

SettingsStore::~SettingsStore()
{
    if (m_sizesWatcher) {
        m_sizesWatcher->disconnect(this);
        m_sizesWatcher->deleteLater();
        m_sizesWatcher = nullptr;
    }
}

QString SettingsStore::configDir()
{
    // AppConfigLocation 在 macOS 是 ~/Library/Preferences/<app>，Linux 是
    // ~/.config/<org>/<app>：都和 Omarchy 自己的 ~/.config/omarchy 分开。
    // 个别平台/配置下 AppConfigLocation 不带应用名，这里补上，避免落到公共目录里。
    QString dir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    if (dir.isEmpty()) {
        dir = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
            + QStringLiteral("/omart");
    }
    while (dir.endsWith(QLatin1Char('/')))
        dir.chop(1);
    const QString app = QCoreApplication::applicationName();
    if (!app.isEmpty() && !dir.endsWith(QLatin1Char('/') + app))
        dir += QLatin1Char('/') + app;
    return dir;
}

QString SettingsStore::configFilePath()
{
    return configDir() + QStringLiteral("/settings.json");
}

QString SettingsStore::defaultAppUpdateFeed()
{
    return kDefaultAppUpdateFeed;
}

QString SettingsStore::effectiveRegistryBase() const
{
    QString b = m_registryBase.trimmed();
    if (!b.startsWith(QStringLiteral("http://")) && !b.startsWith(QStringLiteral("https://")))
        return {};
    while (b.endsWith(QLatin1Char('/')))
        b.chop(1);
    return b;
}

void SettingsStore::load()
{
    QFile f(configFilePath());
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject())
        return;
    const QJsonObject o = doc.object();
    if (o.contains(QStringLiteral("registryBase")))
        m_registryBase = o.value(QStringLiteral("registryBase")).toString().trimmed();
    if (o.contains(QStringLiteral("themeMode")))
        m_themeMode = normalizeThemeMode(o.value(QStringLiteral("themeMode")).toString());
    if (o.contains(QStringLiteral("radiusOverride")))
        m_radiusOverride = clampRadius(o.value(QStringLiteral("radiusOverride")).toInt(-1));
    if (o.contains(QStringLiteral("textSizeOverride")))
        m_textSizeOverride = clampTextSize(o.value(QStringLiteral("textSizeOverride")).toInt(-1));
    if (o.contains(QStringLiteral("autoCheckUpdates")))
        m_autoCheckUpdates = o.value(QStringLiteral("autoCheckUpdates")).toBool(true);
    if (o.contains(QStringLiteral("appUpdateFeed")))
        m_appUpdateFeed = o.value(QStringLiteral("appUpdateFeed")).toString().trimmed();
}

void SettingsStore::save() const
{
    const QString dir = configDir();
    QDir().mkpath(dir);
    QJsonObject o;
    o.insert(QStringLiteral("registryBase"), m_registryBase);
    o.insert(QStringLiteral("themeMode"), m_themeMode);
    o.insert(QStringLiteral("radiusOverride"), m_radiusOverride);
    o.insert(QStringLiteral("textSizeOverride"), m_textSizeOverride);
    o.insert(QStringLiteral("autoCheckUpdates"), m_autoCheckUpdates);
    o.insert(QStringLiteral("appUpdateFeed"), m_appUpdateFeed);
    QSaveFile f(configFilePath());
    if (!f.open(QIODevice::WriteOnly))
        return;
    f.write(QJsonDocument(o).toJson(QJsonDocument::Indented));
    f.commit();
}

void SettingsStore::setRegistryBase(const QString &v)
{
    const QString t = v.trimmed();
    if (t == m_registryBase)
        return;
    m_registryBase = t;
    save();
    emit registryBaseChanged();
    emit dataInfoChanged();
}

void SettingsStore::setThemeMode(const QString &v)
{
    const QString t = normalizeThemeMode(v);
    if (t == m_themeMode)
        return;
    m_themeMode = t;
    save();
    emit themeModeChanged();
}

void SettingsStore::setRadiusOverride(int v)
{
    const int r = clampRadius(v);
    if (r == m_radiusOverride)
        return;
    m_radiusOverride = r;
    save();
    emit radiusOverrideChanged();
}

void SettingsStore::setTextSizeOverride(int v)
{
    const int s = clampTextSize(v);
    if (s == m_textSizeOverride)
        return;
    m_textSizeOverride = s;
    save();
    emit textSizeOverrideChanged();
}

void SettingsStore::setAutoCheckUpdates(bool v)
{
    if (v == m_autoCheckUpdates)
        return;
    m_autoCheckUpdates = v;
    save();
    emit autoCheckUpdatesChanged();
}

void SettingsStore::setAppUpdateFeed(const QString &v)
{
    const QString t = v.trimmed();
    if (t == m_appUpdateFeed)
        return;
    m_appUpdateFeed = t;
    save();
    emit appUpdateFeedChanged();
}

void SettingsStore::resetToDefaults()
{
    setRegistryBase(QString());
    setThemeMode(QStringLiteral("auto"));
    setRadiusOverride(-1);
    setTextSizeOverride(-1);
    setAutoCheckUpdates(true);
    setAppUpdateFeed(defaultAppUpdateFeed());
}

void SettingsStore::attach(CatalogModel *catalog, RegistryModel *registry, Http *http)
{
    m_catalog = catalog;
    m_registry = registry;
    m_http = http;
    // dataInfo() 里的目录数量 / ETag / 构建时间、注册表生效基址都随这些对象变化：
    // 它们一变就发 dataInfoChanged()（QML 只重新读一遍便宜的 dataInfo()，不触发遍历）。
    if (m_catalog) {
        connect(m_catalog, &CatalogModel::countChanged, this, &SettingsStore::dataInfoChanged);
        connect(m_catalog, &CatalogModel::loadedChanged, this, &SettingsStore::dataInfoChanged);
    }
    if (m_registry) {
        connect(m_registry, &RegistryModel::baseChanged, this, &SettingsStore::dataInfoChanged);
        connect(m_registry, &RegistryModel::countChanged, this, &SettingsStore::dataInfoChanged);
    }
}

QVariantMap SettingsStore::buildDataInfo() const
{
    QVariantMap m;
    m.insert(QStringLiteral("configPath"), configFilePath());
    const QString cacheDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    m.insert(QStringLiteral("cacheDir"), cacheDir);
    const QString db = CatalogHelper::dbPath();
    m.insert(QStringLiteral("catalogDb"), db);
    const QFileInfo dbInfo(db);
    m.insert(QStringLiteral("catalogDbSize"), dbInfo.exists() ? dbInfo.size() : qint64(0));
    m.insert(QStringLiteral("catalogBuiltAt"), m_catalog ? m_catalog->builtAt() : QString());
    m.insert(QStringLiteral("catalogBuiltAtText"), m_catalog ? m_catalog->updatedText() : QString());
    m.insert(QStringLiteral("catalogEtag"), m_catalog ? m_catalog->dbEtag() : QString());
    m.insert(QStringLiteral("catalogCount"), m_catalog ? m_catalog->total() : 0);
    m.insert(QStringLiteral("httpCacheBytes"), m_httpCacheBytes < 0 ? qint64(0) : m_httpCacheBytes);
    m.insert(QStringLiteral("helperPath"), CatalogHelper::helperPath());
    m.insert(QStringLiteral("stateDir"), RegistryClient::stateDir());
    m.insert(QStringLiteral("appVersion"), QCoreApplication::applicationVersion());

    const QString custom = effectiveRegistryBase();
    const bool customValid = !custom.isEmpty();
    QString effective = custom;
    if (!customValid) {
        // 空 = 自动探测（plugins.omarchy.org 成功就用它，否则 plugins-2.omarchy.org）；
        // RegistryModel 解析完成后报告它实际用的基址。
        effective = (m_registry && m_registry->resolved() && !m_registry->baseUrl().isEmpty())
            ? m_registry->baseUrl()
            : QStringLiteral("https://plugins.omarchy.org");
    }
    m.insert(QStringLiteral("registryBaseEffective"), effective);
    m.insert(QStringLiteral("registryBaseAuto"), !customValid);

    // 已 TOFU 固定的注册表签名公钥（按主机分开存）。
    QVariantList keys;
    const QDir stateDir(RegistryClient::stateDir());
    const QStringList files = stateDir.entryList({QStringLiteral("signing-key*.pub")}, QDir::Files, QDir::Name);
    for (const QString &name : files) {
        QFile f(stateDir.filePath(name));
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const QByteArray raw = Verifier::fromBase64(QString::fromLatin1(f.readAll()).trimmed());
        QString host = QStringLiteral("default");
        const QString prefix = QStringLiteral("signing-key-");
        const QString suffix = QStringLiteral(".pub");
        if (name.size() > prefix.size() + suffix.size() && name.startsWith(prefix) && name.endsWith(suffix))
            host = name.mid(prefix.size(), name.size() - prefix.size() - suffix.size());
        QVariantMap k;
        k.insert(QStringLiteral("host"), host);
        k.insert(QStringLiteral("fingerprint"), raw.size() == 32 ? Verifier::fingerprint(raw) : QString());
        k.insert(QStringLiteral("path"), f.fileName());
        keys.append(k);
    }
    m.insert(QStringLiteral("pinnedKeys"), keys);
    return m;
}

QVariantMap SettingsStore::dataInfo()
{
    // 纯函数（便宜字段现算 + 后台线程算好的 http 缓存大小）：不触发遍历，
    // 否则 QML 在 dataInfoChanged 里再调 dataInfo() 会无限重跑 worker。
    return buildDataInfo();
}

void SettingsStore::refreshDataInfo()
{
    // 触发一次后台的缓存大小遍历；立刻发一次 dataInfoChanged 让界面先刷新便宜字段，
    // worker 算完再发一次。
    startSizesWalk();
    emit dataInfoChanged();
}

void SettingsStore::startSizesWalk()
{
    if (m_sizesWalkRunning)
        return;
    m_sizesWalkRunning = true;
    const QString httpDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/http");
    auto *watcher = new QFutureWatcher<qint64>(this);
    m_sizesWatcher = watcher;
    connect(watcher, &QFutureWatcher<qint64>::finished, this, [this, watcher]() {
        m_httpCacheBytes = watcher->result();
        watcher->deleteLater();
        if (m_sizesWatcher == watcher)
            m_sizesWatcher = nullptr;
        m_sizesWalkRunning = false;
        emit dataInfoChanged();
    });
    watcher->setFuture(QtConcurrent::run([httpDir]() { return directorySize(httpDir); }));
}

void SettingsStore::clearHttpCache()
{
    if (m_http)
        m_http->clearCache();
    m_httpCacheBytes = 0;
    emit dataInfoChanged();
    refreshDataInfo();
}

void SettingsStore::resetCatalogIndex()
{
    if (m_catalog)
        m_catalog->resetIndex();
    emit dataInfoChanged();
}

void SettingsStore::resetPinnedKeys()
{
    // 删掉 TOFU 固定的公钥文件 = 下次安装重新信任一次注册表公钥。
    const QDir stateDir(RegistryClient::stateDir());
    const QStringList files = stateDir.entryList({QStringLiteral("signing-key*.pub")}, QDir::Files);
    for (const QString &name : files)
        QFile::remove(stateDir.filePath(name));
    emit dataInfoChanged();
}

void SettingsStore::openConfigFolder()
{
    QDir().mkpath(configDir());
    QDesktopServices::openUrl(QUrl::fromLocalFile(configDir()));
}

void SettingsStore::openCacheFolder()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    QDir().mkpath(dir);
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}

bool SettingsStore::openUrl(const QString &url)
{
    const QUrl u(url.trimmed());
    if (!u.isValid() || !(u.scheme() == QLatin1String("http") || u.scheme() == QLatin1String("https")
                          || u.scheme() == QLatin1String("mailto")))
        return false;
    return QDesktopServices::openUrl(u);
}
