#pragma once

#include <QColor>
#include <QFileSystemWatcher>
#include <QHash>
#include <QLocalSocket>
#include <QObject>
#include <QProcess>
#include <QTimer>
#include <QVariantMap>

// 跟随 Omarchy 主题：整份调色板、明暗、Hyprland 的窗口圆角（radius）、
// 以及 `omarchy display text size` 设置的界面字号（textSize）。
// 实现思路对齐 Omarchy 官方 app skill（omarchy-make-app）里的 Theme 模板：
// 读 ~/.local/state/omarchy/current/theme/colors.toml，监听文件变化，
// 只在 Hyprland 事件套接字报 configreloaded 时重新问 hyprctl 要圆角，不轮询。
//
// QML 侧既可以用 theme.background / accent / foreground / light / radius /
// textSize，也可以继续用 theme.colors.* （派生好的整套颜色）。
class Theme : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap colors READ colors NOTIFY changed)
    Q_PROPERTY(QColor accent READ accent NOTIFY changed)
    Q_PROPERTY(QColor accentForeground READ accentForeground NOTIFY changed)
    Q_PROPERTY(QColor background READ background NOTIFY changed)
    Q_PROPERTY(QColor foreground READ foreground NOTIFY changed)
    Q_PROPERTY(bool light READ light NOTIFY changed)
    Q_PROPERTY(int radius READ radius NOTIFY changed)
    Q_PROPERTY(int textSize READ textSize NOTIFY changed)
    Q_PROPERTY(QString name READ name NOTIFY changed)
    Q_PROPERTY(bool fromOmarchy READ fromOmarchy NOTIFY changed)
    // 设置对话框里的覆盖项；改了会立刻发 changed()。
    Q_PROPERTY(QString themeMode READ themeMode WRITE setThemeMode NOTIFY changed)
    Q_PROPERTY(QString effectiveMode READ effectiveMode NOTIFY changed)
    Q_PROPERTY(int radiusOverride READ radiusOverride WRITE setRadiusOverride NOTIFY changed)
    Q_PROPERTY(int textSizeOverride READ textSizeOverride WRITE setTextSizeOverride NOTIFY changed)

public:
    // 测试可传临时目录、假的 hyprctl 和自己的事件套接字。
    explicit Theme(const QString &directory = {}, QObject *parent = nullptr, const QString &hyprctl = {},
                   const QString &hyprlandEvents = {});
    ~Theme() override;

    QVariantMap colors() const { return m_derived; }
    QColor accent() const { return color(QStringLiteral("accent")); }
    QColor accentForeground() const;
    QColor background() const { return color(QStringLiteral("background")); }
    QColor foreground() const { return color(QStringLiteral("foreground")); }
    bool light() const { return m_light; }
    int radius() const { return m_radius; }
    int textSize() const { return m_textSize; }
    QString name() const { return m_name; }
    bool fromOmarchy() const { return m_fromOmarchy; }

    // "auto"（跟 Omarchy 主题文件）| "dark" | "light"（强制用内置兜底调色板）。
    QString themeMode() const { return m_themeMode; }
    void setThemeMode(const QString &mode);
    // 实际生效的明暗（auto 时来自主题文件 / 背景亮度）。
    QString effectiveMode() const { return m_light ? QStringLiteral("light") : QStringLiteral("dark"); }
    // -1 = 跟 Hyprland（Hyprctl/环境变量预览），0..24 = 固定圆角。
    int radiusOverride() const { return m_radiusOverride; }
    void setRadiusOverride(int radius);
    // -1 = 跟 ~/.config/omarchy/shell.toml，9..32 = 固定字号。
    int textSizeOverride() const { return m_textSizeOverride; }
    void setTextSizeOverride(int size);

    struct Palette {
        QHash<QString, QColor> colors;
        bool light = false;
    };
    static Palette readThemeColors(const QString &path);

    Q_INVOKABLE void reload();

signals:
    void changed();

private:
    QColor color(const QString &key) const;
    void refreshRounding();
    void readTextSize();
    void applyRadius();
    void applyTextSize();
    void rebuildDerived();
    void watch();

    QString m_directory;
    QString m_shellToml;
    QHash<QString, QColor> m_colors;
    QVariantMap m_derived;
    bool m_light = false;
    bool m_fromOmarchy = false;
    QString m_name = QStringLiteral("dark");
    int m_radius = 0;
    int m_textSize = 12;
    QString m_themeMode = QStringLiteral("auto");
    int m_radiusOverride = -1;      // -1 = 跟 Hyprland
    int m_textSizeOverride = -1;    // -1 = 跟 shell.toml
    int m_hyprRadius = 0;           // Hyprland 报告的（或 OMART_RADIUS 预览的）原始圆角
    int m_shellTextSize = 12;       // shell.toml 里的 [font] base-size
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
    QString m_hyprctl;
    bool m_roundingAgain = false;
    QProcess m_roundingProcess;
    QTimer m_roundingTimeout;
    QLocalSocket m_events;
    QTimer m_reconnect;
};
