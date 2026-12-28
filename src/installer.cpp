#include "installer.h"
#include "registryclient.h"

#include <QFutureWatcher>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>
#include <QtConcurrent>

namespace {
const int kLogLimit = 60000;
}

Installer::Installer(QObject *parent)
    : QObject(parent)
{
}

bool Installer::omarchyAvailable() const
{
    // The override exists for previewing the UI on a machine without Omarchy.
    if (qEnvironmentVariableIsSet("OMARCHY_PLUGIN_STORE_FORCE_CLI"))
        return true;
    return RegistryClient::omarchyAvailable();
}

void Installer::setBusy(const QString &id, const QString &kind)
{
    if (m_busy == !id.isEmpty() && m_busyId == id && m_busyKind == kind)
        return;
    m_busy = !id.isEmpty();
    m_busyId = id;
    m_busyKind = kind;
    emit busyChanged();
}

void Installer::appendLog(const QString &line)
{
    m_log += line;
    if (!m_log.endsWith(QLatin1Char('\n')))
        m_log += QLatin1Char('\n');
    if (m_log.size() > kLogLimit)
        m_log = m_log.right(kLogLimit);
    emit logChanged();
}

void Installer::clearLog()
{
    m_log.clear();
    emit logChanged();
}

QString Installer::gitUrlFromCommand(const QString &installCommand) const
{
    const QStringList parts = installCommand.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (const QString &p : parts) {
        if (p.startsWith(QStringLiteral("http://")) || p.startsWith(QStringLiteral("https://"))
            || p.startsWith(QStringLiteral("git@")) || p.startsWith(QStringLiteral("ssh://")))
            return p;
    }
    return {};
}

void Installer::runCli(const QString &id, const QString &kind, const QStringList &args)
{
    if (m_busy) {
        emit finished(id, false, QStringLiteral("已有安装任务在进行"));
        return;
    }
    if (!omarchyAvailable()) {
        emit finished(id, false, QStringLiteral("未找到 omarchy 命令：只能在 Omarchy (Arch Linux) 上安装"));
        return;
    }

    setBusy(id, kind);
    appendLog(QStringLiteral("$ omarchy %1").arg(args.join(QLatin1Char(' '))));

    auto *p = new QProcess(this);
    m_proc = p;
    p->setProcessChannelMode(QProcess::MergedChannels);
    connect(p, &QProcess::readyReadStandardOutput, this, [this, p]() {
        const QString text = QString::fromUtf8(p->readAllStandardOutput());
        for (const QString &line : text.split(QLatin1Char('\n'))) {
            if (!line.trimmed().isEmpty())
                appendLog(line);
        }
    });
    connect(p, &QProcess::errorOccurred, this, [this, p, id](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            appendLog(QStringLiteral("无法启动 omarchy: %1").arg(p->errorString()));
        }
    });
    connect(p, &QProcess::finished, this, [this, p, id](int code, QProcess::ExitStatus status) {
        const QString tail = QString::fromUtf8(p->readAllStandardOutput()).trimmed();
        if (!tail.isEmpty())
            appendLog(tail);
        p->deleteLater();
        m_proc = nullptr;
        setBusy({}, {});
        const bool ok = status == QProcess::NormalExit && code == 0;
        QString message;
        if (ok) {
            message = QStringLiteral("完成");
        } else {
            message = tail.isEmpty() ? QStringLiteral("退出码 %1").arg(code) : tail;
        }
        appendLog(ok ? QStringLiteral("✓ 完成") : QStringLiteral("✗ 失败: %1").arg(message));
        emit finished(id, ok, message);
    });

    // Generous guard: a git clone of a big plugin repo can take a while.
    QTimer::singleShot(300000, p, [this, p]() {
        if (p->state() != QProcess::NotRunning) {
            appendLog(QStringLiteral("超时，已终止"));
            p->kill();
        }
    });

    p->start(QStringLiteral("omarchy"), args);
}

void Installer::installLegacy(const QString &id, const QString &url)
{
    if (url.isEmpty()) {
        emit finished(id, false, QStringLiteral("该插件没有可用的安装地址（Manual setup）"));
        return;
    }
    runCli(id, QStringLiteral("install"),
           {QStringLiteral("plugin"), QStringLiteral("add"), url, QStringLiteral("--enable"), QStringLiteral("--yes")});
}

void Installer::installRegistry(const QString &publisher, const QString &name, const QString &version,
                                const QString &id, const QString &baseUrl)
{
    if (m_busy) {
        emit finished(id, false, QStringLiteral("已有安装任务在进行"));
        return;
    }
    if (!omarchyAvailable()) {
        emit finished(id, false, QStringLiteral("未找到 omarchy 命令：只能在 Omarchy (Arch Linux) 上安装"));
        return;
    }

    setBusy(id, QStringLiteral("install"));
    appendLog(QStringLiteral("→ 注册表签名安装 %1/%2 %3").arg(publisher, name, version.isEmpty() ? QStringLiteral("(latest)") : version));

    auto *watcher = new QFutureWatcher<RegistryResult>(this);
    connect(watcher, &QFutureWatcher<RegistryResult>::finished, this, [this, watcher, id]() {
        const RegistryResult r = watcher->result();
        watcher->deleteLater();
        setBusy({}, {});
        if (r.ok)
            appendLog(QStringLiteral("✓ 已安装 %1").arg(r.id));
        else
            appendLog(QStringLiteral("✗ 安装失败: %1").arg(r.error));
        emit finished(id, r.ok, r.ok ? QStringLiteral("已安装") : r.error);
    });

    watcher->setFuture(QtConcurrent::run([this, publisher, name, version, baseUrl]() {
        RegistryResult r;
        RegistryClient client([this](const QString &line) {
            QMetaObject::invokeMethod(this, [this, line]() { appendLog(line); }, Qt::QueuedConnection);
        });
        client.setBaseUrl(baseUrl);
        r.ok = client.install(publisher, name, version, r.id, r.error);
        return r;
    }));
}

void Installer::removePlugin(const QString &id)
{
    runCli(id, QStringLiteral("remove"), {QStringLiteral("plugin"), QStringLiteral("remove"), id, QStringLiteral("--yes")});
}

void Installer::updatePlugin(const QString &id)
{
    runCli(id, QStringLiteral("update"), {QStringLiteral("plugin"), QStringLiteral("update"), id, QStringLiteral("--yes")});
}
