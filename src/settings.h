#pragma once

#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

class CatalogModel;
class Http;
class RegistryModel;
class QFutureWatcherBase;

// Persistent app settings + the data helpers the Settings dialog needs.
//
//  - 存到 QStandardPaths::AppConfigLocation/settings.json（macOS 上是
//    ~/Library/Preferences/omart/，Linux 上是 ~/.config/<org>/<app>/），
//    不和 Omarchy 自己的 ~/.config/omarchy 冲突。每次改动立即原子写盘（QSaveFile），
//    文件只有几百字节，不会卡界面。
//  - 每个 Q_PROPERTY 直接给 QML 用（QML 里 context property 名叫 settings）；
//    main.cpp 把 registryBaseChanged / themeModeChanged / radiusOverrideChanged /
//    textSizeOverrideChanged 接到 RegistryModel 和 Theme 上。
//  - 缓存目录大小的遍历放在 QtConcurrent 的 worker 线程里（dataInfo() 先返回旧值，
//    算完发 dataInfoChanged()），界面线程不做任何目录遍历。
class SettingsStore : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString registryBase READ registryBase WRITE setRegistryBase NOTIFY registryBaseChanged)
    Q_PROPERTY(QString themeMode READ themeMode WRITE setThemeMode NOTIFY themeModeChanged)
    Q_PROPERTY(int radiusOverride READ radiusOverride WRITE setRadiusOverride NOTIFY radiusOverrideChanged)
    Q_PROPERTY(int textSizeOverride READ textSizeOverride WRITE setTextSizeOverride NOTIFY textSizeOverrideChanged)
    Q_PROPERTY(bool autoCheckUpdates READ autoCheckUpdates WRITE setAutoCheckUpdates NOTIFY autoCheckUpdatesChanged)
    Q_PROPERTY(QString appUpdateFeed READ appUpdateFeed WRITE setAppUpdateFeed NOTIFY appUpdateFeedChanged)
    Q_PROPERTY(QString appUpdateFeedDefault READ appUpdateFeedDefault CONSTANT)

public:
    explicit SettingsStore(QObject *parent = nullptr);
    ~SettingsStore() override;

    // settings.json 所在目录（不存在就建）。与 ~/.config/omarchy 无关。
    static QString configDir();
    static QString configFilePath();
    // 默认的 app 更新源：GitHub releases API（latest release）。
    static QString defaultAppUpdateFeed();

    QString registryBase() const { return m_registryBase; }
    QString themeMode() const { return m_themeMode; }
    int radiusOverride() const { return m_radiusOverride; }
    int textSizeOverride() const { return m_textSizeOverride; }
    bool autoCheckUpdates() const { return m_autoCheckUpdates; }
    QString appUpdateFeed() const { return m_appUpdateFeed; }
    QString appUpdateFeedDefault() const { return defaultAppUpdateFeed(); }

    void setRegistryBase(const QString &v);
    void setThemeMode(const QString &v);
    void setRadiusOverride(int v);
    void setTextSizeOverride(int v);
    void setAutoCheckUpdates(bool v);
    void setAppUpdateFeed(const QString &v);

    // 非空且是 http(s) URL 才算数；空串 = 沿用现有的自动探测。
    QString effectiveRegistryBase() const;

    // 数据面板/重置要用到的其它对象；main.cpp 在构造好后接上。
    void attach(CatalogModel *catalog, RegistryModel *registry, Http *http);

    Q_INVOKABLE QVariantMap dataInfo();
    Q_INVOKABLE void refreshDataInfo();
    Q_INVOKABLE void clearHttpCache();
    Q_INVOKABLE void resetCatalogIndex();
    Q_INVOKABLE void resetPinnedKeys();
    Q_INVOKABLE void openConfigFolder();
    Q_INVOKABLE void openCacheFolder();
    Q_INVOKABLE bool openUrl(const QString &url);
    Q_INVOKABLE void resetToDefaults();

signals:
    void registryBaseChanged();
    void themeModeChanged();
    void radiusOverrideChanged();
    void textSizeOverrideChanged();
    void autoCheckUpdatesChanged();
    void appUpdateFeedChanged();
    void dataInfoChanged();

private:
    void load();
    void save() const;
    QVariantMap buildDataInfo() const;
    void startSizesWalk();

    QString m_registryBase;
    QString m_themeMode = QStringLiteral("auto");
    int m_radiusOverride = -1;
    int m_textSizeOverride = -1;
    bool m_autoCheckUpdates = true;
    QString m_appUpdateFeed;

    CatalogModel *m_catalog = nullptr;
    RegistryModel *m_registry = nullptr;
    Http *m_http = nullptr;

    // 后台算出来的 http 缓存字节数；-1 表示还没算过。
    qint64 m_httpCacheBytes = -1;
    bool m_sizesWalkRunning = false;
    QFutureWatcherBase *m_sizesWatcher = nullptr;
};
