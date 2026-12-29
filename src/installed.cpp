#include "installed.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTimer>
#include <QVector>

InstalledService::InstalledService(QObject *parent)
    : QObject(parent)
{
    refresh();
}

void InstalledService::refresh()
{
    // 上一次 `omarchy plugin list` 还在跑：直接丢弃旧的（杀掉并断开信号），
    // 只让最后一次刷新收尾，保证结果一致、只发一次 changed()。
    if (m_proc) {
        QProcess *old = m_proc;
        m_proc = nullptr;
        old->disconnect(this);
        // kill 之后等 finished 再 deleteLater，免得进程还在退出时就被销毁（Qt 会警告）；
        // 已结束的进程不会再发 finished，直接删。
        QObject::connect(old, &QProcess::finished, old, &QObject::deleteLater);
        if (old->state() == QProcess::NotRunning) {
            old->deleteLater();
        } else {
            old->kill();
            QTimer::singleShot(2000, old, &QObject::deleteLater);   // 兜底，不泄漏
        }
    }
    ++m_gen;

    m_available = !QStandardPaths::findExecutable(QStringLiteral("omarchy")).isEmpty();
    if (!m_available) {
        // 没有 CLI：只做便宜的目录扫描（同步），马上有了结果。
        finishRefresh({}, false);
        return;
    }

    auto *p = new QProcess(this);
    m_proc = p;
    m_buf.clear();
    const int gen = m_gen;
    // stderr 转给本进程，避免告警混进 JSON；stdout 单独读。
    p->setProcessChannelMode(QProcess::ForwardedErrorChannel);

    connect(p, &QProcess::readyReadStandardOutput, this, [this, p, gen]() {
        // 边读边收，防止输出把管道写满而卡住 CLI（结果统一在 finished 里解析）。
        if (p == m_proc && gen == m_gen)
            m_buf += p->readAllStandardOutput();
    });

    // 收尾只做一次；p == m_proc && gen == m_gen 保证被取代的旧进程不会误发。
    auto finish = [this, p, gen](bool ok) {
        if (p != m_proc || gen != m_gen)
            return;
        m_buf += p->readAllStandardOutput();
        const QByteArray out = m_buf;
        m_buf.clear();
        m_proc = nullptr;
        p->disconnect(this);
        p->deleteLater();
        finishRefresh(out, ok);
    };

    connect(p, &QProcess::finished, this, [finish](int, QProcess::ExitStatus status) {
        finish(status == QProcess::NormalExit);
    });
    connect(p, &QProcess::errorOccurred, this, [finish](QProcess::ProcessError e) {
        // FailedToStart 时 QProcess 不会发 finished，必须在这里收尾
        if (e == QProcess::FailedToStart)
            finish(false);
    });

    // 5 秒保护：超时就杀掉，已有输出（通常为空）照样当“没有 CLI 结果”处理。
    QTimer::singleShot(5000, p, [p, gen, this]() {
        if (p == m_proc && gen == m_gen && p->state() != QProcess::NotRunning)
            p->kill();
    });

    p->start(QStringLiteral("omarchy"),
             {QStringLiteral("plugin"), QStringLiteral("list"), QStringLiteral("--json")});
}

void InstalledService::finishRefresh(const QByteArray &cliOutput, bool cliOk)
{
    QSet<QString> ids;
    QVariantList plugins;
    int userCount = 0;

    // 先扫磁盘：~/.config/omarchy/plugins/<dir>/manifest.json 给出 id / 名称 / 版本 /
    // 目录（version 和 dir 是给设置/更新用的附加字段，`omarchy plugin list --json` 里没有）。
    struct DiskPlugin {
        QString entry;
        QString id;
        QString name;
        QString version;
        QString dir;
        QJsonObject manifest;
    };
    QVector<DiskPlugin> disk;
    const QDir dir(QDir::homePath() + QStringLiteral("/.config/omarchy/plugins"));
    if (dir.exists()) {
        const QStringList entries = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
        for (const QString &entry : entries) {
            QFile f(dir.filePath(entry + QStringLiteral("/manifest.json")));
            if (!f.open(QIODevice::ReadOnly))
                continue;
            const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
            DiskPlugin d;
            d.entry = entry;
            d.id = o.value(QStringLiteral("id")).toString(entry);
            if (d.id.isEmpty())
                d.id = entry;
            d.name = o.value(QStringLiteral("name")).toString(d.id);
            d.version = o.value(QStringLiteral("version")).toString();
            d.dir = dir.filePath(entry);
            d.manifest = o;
            disk.append(d);
        }
    }
    const auto findDisk = [&disk](const QString &id) -> const DiskPlugin * {
        for (const DiskPlugin &d : disk) {
            if (d.id == id || d.entry == id)
                return &d;
        }
        return nullptr;
    };

    if (cliOk) {
        const QJsonArray arr = QJsonDocument::fromJson(cliOutput).array();
        for (const QJsonValue &v : arr) {
            const QJsonObject o = v.toObject();
            const QString id = o.value(QStringLiteral("id")).toString();
            if (id.isEmpty() || ids.contains(id))
                continue;
            const bool firstParty = o.value(QStringLiteral("firstParty")).toBool();
            const DiskPlugin *d = findDisk(id);
            QVariantMap m;
            m.insert(QStringLiteral("id"), id);
            m.insert(QStringLiteral("name"), o.value(QStringLiteral("name")).toString(d ? d->name : id));
            m.insert(QStringLiteral("enabled"), o.value(QStringLiteral("enabled")).toBool());
            m.insert(QStringLiteral("firstParty"), firstParty);
            m.insert(QStringLiteral("kinds"), o.value(QStringLiteral("kinds")).toArray().toVariantList());
            m.insert(QStringLiteral("version"), o.value(QStringLiteral("version")).toString(d ? d->version : QString()));
            m.insert(QStringLiteral("dir"), d ? d->dir : QString());
            plugins.append(m);
            ids.insert(id);
            // 内置插件（omarchy-shell 会连它们一起列出）不算“已安装”
            if (!firstParty)
                ++userCount;
        }
    }

    // Supplement from disk: a plugin folder whose manifest id the shell has not
    // reported yet (or on a machine without the CLI).
    for (const DiskPlugin &d : disk) {
        if (ids.contains(d.id))
            continue;
        const bool firstParty = d.id.startsWith(QStringLiteral("omarchy."));
        QVariantMap m;
        m.insert(QStringLiteral("id"), d.id);
        m.insert(QStringLiteral("name"), d.name);
        m.insert(QStringLiteral("enabled"), false);
        m.insert(QStringLiteral("firstParty"), firstParty);
        m.insert(QStringLiteral("kinds"), d.manifest.value(QStringLiteral("kinds")).toArray().toVariantList());
        m.insert(QStringLiteral("version"), d.version);
        m.insert(QStringLiteral("dir"), d.dir);
        plugins.append(m);
        ids.insert(d.id);
        if (!firstParty)
            ++userCount;
    }

    m_ids = ids;
    m_plugins = plugins;
    m_userCount = userCount;
    emit changed();
}
