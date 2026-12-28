#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVector>
#include <functional>

// Client for the Omarchy plugin registry data plane (plugins.omarchy.org).
//
// Everything this class downloads is verified against the pinned Ed25519 key
// before it is used: config.json, index files, the revocation kill list and the
// tarballs (by sha256 from the signed index). Signed files expire and carry a
// monotonic generation, so a stale mirror cannot roll a client back to an old
// kill list.
//
// One instance is meant to be created and used on a single thread (the installer
// worker); it owns its own QNetworkAccessManager.
class RegistryClient {
public:
    using Log = std::function<void(const QString &)>;

    struct Config {
        QString api;
        QString dlTemplate;
        QString indexTemplate;
        QString revocationsUrl;
        QString signingKeyUrl;
        qint64 generation = 0;
        QDateTime expiresAt;
    };

    struct Version {
        QString vers;
        QString sha256;
        QString license;
        QString minOmarchyVersion;
        qint64 size = 0;
        bool yanked = false;
        QStringList kinds;
    };

    explicit RegistryClient(Log log = {});
    ~RegistryClient();

    void setBaseUrl(const QString &base);
    QString baseUrl() const;

    bool loadConfig(Config &cfg, QString &err);

    // Full signed install: index → revocations → tarball → sha256 → extract →
    // validate → place under ~/.config/omarchy/plugins → rescan → enable.
    bool install(const QString &publisher, const QString &name, const QString &version,
                 QString &installedId, QString &err);

    // Verify the signed data plane for one plugin without installing anything
    // (used by --check-registry to test the trust chain by hand).
    bool selfCheck(const QString &publisher, const QString &name, QString &report, QString &err);

    static QString stateDir();
    static QString pluginsDir();
    static bool omarchyAvailable();
    static QString defaultBaseUrl();
    static QUrl sigUrl(const QUrl &url, qint64 generation);

private:
    QByteArray fetch(const QUrl &url, QString *err, int retries = 3, int timeoutMs = 20000);
    bool ensureTrustedKey(QByteArray &key, QString &err);
    bool fetchSigned(const QUrl &url, QByteArray &out, QString &err);
    bool indexVersions(const Config &cfg, const QString &publisher, const QString &name,
                       QVector<Version> &versions, QString &err);
    bool revocationsAllow(const Config &cfg, const QString &slug, const QString &vers, QString &err);
    void log(const QString &line) const;

    QNetworkAccessManager m_nam;
    QString m_base;
    QByteArray m_key;
    Log m_log;
};
