#pragma once

#include <QObject>
#include <QVariantMap>

// Colours for the UI. When Omarchy's current theme exposes colors.toml, the
// store follows it (background / foreground / accent / ANSI colours), so the
// window sits in the desktop instead of fighting it.
class Theme : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap colors READ colors NOTIFY changed)
    Q_PROPERTY(QString name READ name NOTIFY changed)
    Q_PROPERTY(bool fromOmarchy READ fromOmarchy NOTIFY changed)

public:
    explicit Theme(QObject *parent = nullptr);

    QVariantMap colors() const { return m_colors; }
    QString name() const { return m_name; }
    bool fromOmarchy() const { return m_fromOmarchy; }

    Q_INVOKABLE void reload();

signals:
    void changed();

private:
    QVariantMap m_colors;
    QString m_name = QStringLiteral("dark");
    bool m_fromOmarchy = false;
};
