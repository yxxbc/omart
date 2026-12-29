#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>

class Http;
class InstalledService;
class Installer;
class SettingsStore;
class QFutureWatcherBase;

// Update detection for third-party plugins and for the app itself.
//
//  - 插件更新：对 ~/.config/omarchy/plugins 下每个 git 检出（有 .git）执行
//    `git -C <dir> fetch --quiet origin HEAD`，再比较 `rev-parse HEAD` 和
//    `rev-parse FETCH_HEAD` —— 这正是 `omarchy plugin update <id>` 快进合并前
//    做的判断。不是 git 检出的（注册表装的）标为 not tracked，跳过。
//  - app 更新：GET 设置里的 appUpdateFeed（默认 GitHub releases API，无鉴权），
//    解析 tag_name（或 .txt 纯文本版本号），用 QVersionNumber 和
//    QCoreApplication::applicationVersion() 比较。
//  - updateAll() 复用 Installer::updatePlugin(id)，一次只跑一个（等上一个的
//    finished 再发下一个），并报告进度。
//
// 线程：所有 git 调用都在 QtConcurrent 的 worker 线程里跑（QProcess 的
// waitForFinished 只出现在 worker 里），app 更新检查走 Http::getJson（异步信号），
// 界面线程不阻塞、不轮询。
class UpdateService : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool checking READ checking NOTIFY stateChanged)
    Q_PROPERTY(QString lastChecked READ lastChecked NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    Q_PROPERTY(QVariantList pluginUpdates READ pluginUpdates NOTIFY pluginUpdatesChanged)
    Q_PROPERTY(int pluginUpdatesCount READ pluginUpdatesCount NOTIFY pluginUpdatesChanged)
    Q_PROPERTY(bool appUpdateAvailable READ appUpdateAvailable NOTIFY appUpdateChanged)
    Q_PROPERTY(QString latestAppVersion READ latestAppVersion NOTIFY appUpdateChanged)
    Q_PROPERTY(QString appUpdateUrl READ appUpdateUrl NOTIFY appUpdateChanged)
    Q_PROPERTY(QString appUpdateError READ appUpdateError NOTIFY appUpdateChanged)
    Q_PROPERTY(bool updating READ updating NOTIFY updateProgressChanged)
    Q_PROPERTY(int updateTotal READ updateTotal NOTIFY updateProgressChanged)
    Q_PROPERTY(int updateDone READ updateDone NOTIFY updateProgressChanged)
    Q_PROPERTY(QString updateCurrent READ updateCurrent NOTIFY updateProgressChanged)
    Q_PROPERTY(QString installKind READ installKind NOTIFY installInfoChanged)
    Q_PROPERTY(QString installOwner READ installOwner NOTIFY installInfoChanged)
    Q_PROPERTY(bool applying READ applying NOTIFY applyChanged)
    Q_PROPERTY(QString applyLog READ applyLog NOTIFY applyLogChanged)
    Q_PROPERTY(QString applyAction READ applyAction NOTIFY appUpdateChanged)
    Q_PROPERTY(QString appUpdateAsset READ appUpdateAsset NOTIFY appUpdateChanged)

public:
    // 插件扫描 worker 的返回值（public 只是为了让 cpp 里的自由函数能用到）。
    struct ScanResult {
        QVariantList plugins;
        QString error;
    };
    // git 检出安装：app 更新检查是在 origin 上比 HEAD 与 FETCH_HEAD。
    struct GitAppCheckResult {
        bool ok = false;
        QString head;
        QString remote;
        QString url;
        QString error;
    };
    // 自身更新（包 / git 检出 / 独立二进制）的 worker 返回值。
    struct AppApplyResult {
        bool ok = false;
        QString error;
        QString log;
        bool relaunch = false;
        QString newVersion;
    };

    UpdateService(InstalledService *installed, Installer *installer, SettingsStore *settings, Http *http,
                  QObject *parent = nullptr);
    ~UpdateService() override;

    bool checking() const { return m_checking; }
    QString lastChecked() const { return m_lastChecked; }
    QString error() const { return m_error; }
    QVariantList pluginUpdates() const { return m_pluginUpdates; }
    int pluginUpdatesCount() const;
    bool appUpdateAvailable() const { return m_appUpdateAvailable; }
    QString latestAppVersion() const { return m_latestAppVersion; }
    QString appUpdateUrl() const { return m_appUpdateUrl; }
    QString appUpdateError() const { return m_appUpdateError; }
    bool updating() const { return m_updating; }
    int updateTotal() const { return m_updateTotal; }
    int updateDone() const { return m_updateDone; }
    QString updateCurrent() const { return m_updateCurrent; }

    Q_INVOKABLE void checkNow();
    Q_INVOKABLE void updatePlugin(const QString &id);
    Q_INVOKABLE void updateAll();
    Q_INVOKABLE QString currentAppVersion() const;

    QString installKind() const { return m_installKind; }
    QString installOwner() const { return m_installOwner; }
    bool applying() const { return m_applying; }
    QString applyLog() const { return m_applyLog; }
    QString applyAction() const;
    QString appUpdateAsset() const { return m_assetName; }

    // 自身更新：按安装方式分派（包 → omarchy update 终端；git 检出 → pull+重建+重启；
    // 独立二进制 → 下载 release 资产、校验 sha256、替换后重启）。
    Q_INVOKABLE void applyAppUpdate();
    Q_INVOKABLE void restartApp();
    Q_INVOKABLE QVariantMap appUpdateInfo() const;

    // candidate 是否比 current 新（"v" 前缀、空白都容忍；解析不了当 false）。
    static bool versionIsNewer(const QString &candidate, const QString &current);

signals:
    void stateChanged();
    void pluginUpdatesChanged();
    void appUpdateChanged();
    void updateProgressChanged();
    void updatesFinished(int succeeded, int failed);
    void checkFinished();
    void installInfoChanged();
    void applyChanged();
    void applyLogChanged();
    void applyFinished(bool ok, const QString &message);

private:
    void startPluginScan();
    void startAppCheck();
    void startGitAppCheck();
    void parseAppFeed(const QByteArray &body);
    void detectInstall();
    void applyGitUpdate();
    void applyStandaloneUpdate();
    void applyPackageUpdate();
    void finishApply(bool ok, const QString &message);
    void appendApplyLog(const QString &line);
    void relaunch();
    void maybeFinishCheck();
    void onInstallerFinished(const QString &id, bool ok, const QString &message);
    void startNextUpdate();
    void markPluginUpdated(const QString &id);

    InstalledService *m_installed = nullptr;
    Installer *m_installer = nullptr;
    SettingsStore *m_settings = nullptr;
    Http *m_http = nullptr;

    bool m_checking = false;
    bool m_scanPending = false;
    bool m_appPending = false;
    QString m_lastChecked;
    QString m_error;
    QVariantList m_pluginUpdates;

    bool m_appUpdateAvailable = false;
    QString m_latestAppVersion;
    QString m_appUpdateUrl;
    QString m_appUpdateError;

    bool m_updating = false;
    int m_updateTotal = 0;
    int m_updateDone = 0;
    int m_updateOk = 0;
    int m_updateFail = 0;
    QString m_updateCurrent;
    QStringList m_updateQueue;

    QFutureWatcherBase *m_scanWatcher = nullptr;
    QFutureWatcherBase *m_gitCheckWatcher = nullptr;
    QFutureWatcherBase *m_applyWatcher = nullptr;

    QString m_installKind = QStringLiteral("unknown");   // package | git | standalone | unknown
    QString m_installOwner;                              // 包名或检出目录
    bool m_applying = false;
    QString m_applyLog;
    // standalone：发布 feed 里为当前平台挑中的资产及其 .sha256
    QString m_assetName;
    QString m_assetUrl;
    QString m_assetShaUrl;
};
