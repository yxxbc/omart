#include "installer.h"
#include "registryclient.h"

#include <QFutureWatcher>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>
#include <QtConcurrent>

#include <memory>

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
    if (qEnvironmentVariableIsSet("OMART_FORCE_CLI"))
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
        emit finished(id, false, QStringLiteral("Another install or update is already in progress"));
        return;
    }
    if (!omarchyAvailable()) {
        emit finished(id, false, QStringLiteral("omarchy command not found: installs are only available on Omarchy (Arch Linux)"));
        return;
    }

    setBusy(id, kind);
    appendLog(QStringLiteral("$ omarchy %1").arg(args.join(QLatin1Char(' '))));
    m_cliBuf.clear();
    m_cliTail.clear();

    auto *p = new QProcess(this);
    m_proc = p;
    p->setProcessChannelMode(QProcess::MergedChannels);

    // 收尾只做一次（FailedToStart 与 finished 在 Qt 里互斥，仍用共享标记兜底）：
    // 把没换行的尾巴冲刷成最后一行、清 busy、发 finished。
    auto finalized = std::make_shared<bool>(false);
    auto finishOnce = [this, p, id, finalized](bool ok, const QString &detail) {
        if (*finalized)
            return;
        *finalized = true;
        const QString rest = QString::fromUtf8(m_cliBuf).trimmed();
        m_cliBuf.clear();
        if (!rest.isEmpty())
            appendLog(rest);
        p->disconnect(this);
        if (m_proc == p)
            m_proc = nullptr;
        p->deleteLater();
        setBusy({}, {});
        const QString message = ok ? QStringLiteral("Done") : detail;
        appendLog(ok ? QStringLiteral("✓ Done") : QStringLiteral("✗ Failed: %1").arg(message));
        emit finished(id, ok, message);
    };

    // 按行切分流式输出：只有碰到换行的才算一整行，半行先攒在 m_cliBuf 里，
    // 避免一次 readAll 把一行拆成两条日志（或重复）。
    connect(p, &QProcess::readyReadStandardOutput, this, [this, p]() {
        m_cliBuf += p->readAllStandardOutput();
        drainCliLines();
    });
    connect(p, &QProcess::errorOccurred, this, [p, finishOnce](QProcess::ProcessError e) {
        // 启动失败时不会发 finished：在这里清 busy，否则 UI 永远卡在“安装中”
        if (e == QProcess::FailedToStart)
            finishOnce(false, QStringLiteral("Could not start omarchy: %1").arg(p->errorString()));
    });
    connect(p, &QProcess::finished, this, [this, p, finishOnce](int code, QProcess::ExitStatus status) {
        m_cliBuf += p->readAllStandardOutput();
        drainCliLines();   // 剩下的完整行写进日志；最后那个半行由 finishOnce 冲刷。
        const QString pending = QString::fromUtf8(m_cliBuf).trimmed();
        const QString tail = pending.isEmpty() ? m_cliTail : pending;
        const bool ok = status == QProcess::NormalExit && code == 0;
        if (ok) {
            finishOnce(true, QString());
            return;
        }
        const QString why = status == QProcess::CrashExit
            ? QStringLiteral("process was terminated or crashed")
            : (tail.isEmpty() ? QStringLiteral("exit code %1").arg(code) : tail);
        finishOnce(false, why);
    });

    // Generous guard: a git clone of a big plugin repo can take a while.
    // （kill 后 finished 会带着 CrashExit 进来，正常走收尾清 busy 并冲刷尾巴。）
    QTimer::singleShot(300000, p, [this, p]() {
        if (p->state() != QProcess::NotRunning) {
            appendLog(QStringLiteral("Timed out, terminated"));
            p->kill();
        }
    });

    p->start(QStringLiteral("omarchy"), args);
}

void Installer::drainCliLines()
{
    int nl = m_cliBuf.indexOf('\n');
    while (nl >= 0) {
        const QString line = QString::fromUtf8(m_cliBuf.left(nl)).trimmed();
        m_cliBuf.remove(0, nl + 1);
        if (!line.isEmpty()) {
            appendLog(line);
            m_cliTail = line;
        }
        nl = m_cliBuf.indexOf('\n');
    }
}

void Installer::installLegacy(const QString &id, const QString &url)
{
    const QString u = url.trimmed();
    if (u.isEmpty()) {
        emit finished(id, false, QStringLiteral("This plugin has no install URL (manual setup)"));
        return;
    }
    // 早于 CLI 拦住非 git 地址（omarchy-git-url-check 也会拒，这里先给清楚的提示）
    const bool allowed = u.startsWith(QStringLiteral("http://")) || u.startsWith(QStringLiteral("https://"))
        || u.startsWith(QStringLiteral("ssh://")) || u.startsWith(QStringLiteral("git@"));
    if (!allowed) {
        emit finished(id, false, QStringLiteral("Unsupported install URL: %1").arg(u));
        return;
    }
    runCli(id, QStringLiteral("install"),
           {QStringLiteral("plugin"), QStringLiteral("add"), u, QStringLiteral("--enable"), QStringLiteral("--yes")});
}

void Installer::installRegistry(const QString &publisher, const QString &name, const QString &version,
                                const QString &id, const QString &baseUrl)
{
    if (m_busy) {
        emit finished(id, false, QStringLiteral("Another install or update is already in progress"));
        return;
    }
    if (!omarchyAvailable()) {
        emit finished(id, false, QStringLiteral("omarchy command not found: installs are only available on Omarchy (Arch Linux)"));
        return;
    }

    setBusy(id, QStringLiteral("install"));
    appendLog(QStringLiteral("→ Signed registry install %1/%2 %3").arg(publisher, name, version.isEmpty() ? QStringLiteral("(latest)") : version));

    auto *watcher = new QFutureWatcher<RegistryResult>(this);
    connect(watcher, &QFutureWatcher<RegistryResult>::finished, this, [this, watcher, id]() {
        const RegistryResult r = watcher->result();
        watcher->deleteLater();
        setBusy({}, {});
        if (r.ok)
            appendLog(QStringLiteral("✓ Installed %1").arg(r.id));
        else
            appendLog(QStringLiteral("✗ Install failed: %1").arg(r.error));
        emit finished(id, r.ok, r.ok ? QStringLiteral("Installed") : r.error);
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
