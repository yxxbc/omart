#pragma once

#include <QObject>
#include <QSet>
#include <QVariantList>

// What is installed on this machine: reads `omarchy plugin list --json` and, as
// a fallback, the plugin folders under ~/.config/omarchy/plugins.
class InstalledService : public QObject {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY changed)
    Q_PROPERTY(bool available READ available NOTIFY changed)
    Q_PROPERTY(QVariantList plugins READ plugins NOTIFY changed)

public:
    explicit InstalledService(QObject *parent = nullptr);

    Q_INVOKABLE void refresh();

    int count() const { return m_ids.size(); }
    bool available() const { return m_available; }
    QVariantList plugins() const { return m_plugins; }
    QSet<QString> ids() const { return m_ids; }

signals:
    void changed();

private:
    QSet<QString> m_ids;
    QVariantList m_plugins;
    bool m_available = false;
};
