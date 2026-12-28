#include "installed.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>

InstalledService::InstalledService(QObject *parent)
    : QObject(parent)
{
    refresh();
}

void InstalledService::refresh()
{
    m_ids.clear();
    m_plugins.clear();
    m_available = !QStandardPaths::findExecutable(QStringLiteral("omarchy")).isEmpty();

    if (m_available) {
        QProcess p;
        p.start(QStringLiteral("omarchy"), {QStringLiteral("plugin"), QStringLiteral("list"), QStringLiteral("--json")});
        if (p.waitForFinished(5000)) {
            const QJsonArray arr = QJsonDocument::fromJson(p.readAllStandardOutput()).array();
            for (const QJsonValue &v : arr) {
                const QJsonObject o = v.toObject();
                const QString id = o.value(QStringLiteral("id")).toString();
                if (id.isEmpty())
                    continue;
                QVariantMap m;
                m.insert(QStringLiteral("id"), id);
                m.insert(QStringLiteral("name"), o.value(QStringLiteral("name")).toString(id));
                m.insert(QStringLiteral("enabled"), o.value(QStringLiteral("enabled")).toBool());
                m.insert(QStringLiteral("firstParty"), o.value(QStringLiteral("firstParty")).toBool());
                m.insert(QStringLiteral("kinds"), o.value(QStringLiteral("kinds")).toArray().toVariantList());
                m_plugins.append(m);
                m_ids.insert(id);
            }
        }
    }

    // Supplement from disk: a plugin folder whose manifest id the shell has not
    // reported yet (or on a machine without the CLI).
    const QDir dir(QDir::homePath() + QStringLiteral("/.config/omarchy/plugins"));
    if (dir.exists()) {
        const QStringList entries = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
        for (const QString &entry : entries) {
            QFile f(dir.filePath(entry + QStringLiteral("/manifest.json")));
            if (!f.open(QIODevice::ReadOnly))
                continue;
            const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
            const QString id = o.value(QStringLiteral("id")).toString(entry);
            if (id.isEmpty() || m_ids.contains(id))
                continue;
            QVariantMap m;
            m.insert(QStringLiteral("id"), id);
            m.insert(QStringLiteral("name"), o.value(QStringLiteral("name")).toString(id));
            m.insert(QStringLiteral("enabled"), false);
            m.insert(QStringLiteral("firstParty"), id.startsWith(QStringLiteral("omarchy.")));
            m.insert(QStringLiteral("kinds"), o.value(QStringLiteral("kinds")).toArray().toVariantList());
            m_plugins.append(m);
            m_ids.insert(id);
        }
    }

    emit changed();
}
