#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>

class QProcess;

// Runs installs, updates and removals in the background and keeps one shared
// log for the UI.
//
//  - Catalog plugins are installed with Omarchy's own CLI:
//    `omarchy plugin add <git-url> --enable --yes`.
//  - Registry plugins go through the signed data plane implemented in
//    RegistryClient (the stock CLI does not speak the registry yet).
class Installer : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString busyId READ busyId NOTIFY busyChanged)
    Q_PROPERTY(QString busyKind READ busyKind NOTIFY busyChanged)
    Q_PROPERTY(QString log READ log NOTIFY logChanged)
    Q_PROPERTY(bool omarchyAvailable READ omarchyAvailable CONSTANT)

public:
    struct RegistryResult {
        bool ok = false;
        QString id;
        QString error;
    };

    explicit Installer(QObject *parent = nullptr);

    bool busy() const { return m_busy; }
    QString busyId() const { return m_busyId; }
    QString busyKind() const { return m_busyKind; }
    QString log() const { return m_log; }
    bool omarchyAvailable() const;

    Q_INVOKABLE void installLegacy(const QString &id, const QString &url);
    Q_INVOKABLE void installRegistry(const QString &publisher, const QString &name, const QString &version,
                                     const QString &id, const QString &baseUrl);
    Q_INVOKABLE void removePlugin(const QString &id);
    Q_INVOKABLE void updatePlugin(const QString &id);
    Q_INVOKABLE void clearLog();
    Q_INVOKABLE QString gitUrlFromCommand(const QString &installCommand) const;

signals:
    void finished(const QString &id, bool ok, const QString &message);
    void busyChanged();
    void logChanged();

private:
    void setBusy(const QString &id, const QString &kind);
    void appendLog(const QString &line);
    void runCli(const QString &id, const QString &kind, const QStringList &args);
    void drainCliLines();

    bool m_busy = false;
    QString m_busyId;
    QString m_busyKind;
    QString m_log;
    QProcess *m_proc = nullptr;
    QByteArray m_cliBuf;   // CLI 输出的未成行尾巴（按行切分后才写日志）
    QString m_cliTail;     // CLI 输出的最后一个非空行（失败时作为提示）
};
