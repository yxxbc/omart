// 主题监听思路来自 Omarchy 官方 app skill（omarchy-make-app）的 Theme 模板，
// 原实现见 Omacut（MIT, David Heinemeier Hansson）。
#include "theme.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStandardPaths>
#include <algorithm>
#include <cmath>

namespace {

// 没有 Omarchy 时的兜底：深色底 + Omarchy 的黄色强调色。
const QHash<QString, QColor> &fallbackColors()
{
    static const QHash<QString, QColor> colors{
        {QStringLiteral("accent"), QColor(QStringLiteral("#FFD60A"))},
        {QStringLiteral("background"), QColor(QStringLiteral("#0e0e10"))},
        {QStringLiteral("foreground"), QColor(QStringLiteral("#e6e6e9"))},
        {QStringLiteral("selection"), QColor(QStringLiteral("#3a3a40"))},
        {QStringLiteral("muted"), QColor(QStringLiteral("#5c5c66"))},
        {QStringLiteral("red"), QColor(QStringLiteral("#f7768e"))},
        {QStringLiteral("green"), QColor(QStringLiteral("#9ece6a"))},
        {QStringLiteral("yellow"), QColor(QStringLiteral("#e0af68"))},
        {QStringLiteral("orange"), QColor(QStringLiteral("#ff9e64"))},
        {QStringLiteral("blue"), QColor(QStringLiteral("#7aa2f7"))},
        {QStringLiteral("magenta"), QColor(QStringLiteral("#bb9af7"))},
        {QStringLiteral("cyan"), QColor(QStringLiteral("#7dcfff"))},
    };
    return colors;
}

// 强制亮色（设置里 themeMode = "light"）或没有 Omarchy 的亮色兜底：
// 浅底 + 深色强调色，和 docs/screenshot-light.png 那套手动亮色主题同系。
const QHash<QString, QColor> &fallbackLightColors()
{
    static const QHash<QString, QColor> colors{
        {QStringLiteral("accent"), QColor(QStringLiteral("#c2410c"))},
        {QStringLiteral("background"), QColor(QStringLiteral("#f4f4f5"))},
        {QStringLiteral("foreground"), QColor(QStringLiteral("#1b1b1f"))},
        {QStringLiteral("selection"), QColor(QStringLiteral("#d4d4d8"))},
        {QStringLiteral("muted"), QColor(QStringLiteral("#71717a"))},
        {QStringLiteral("red"), QColor(QStringLiteral("#dc2626"))},
        {QStringLiteral("green"), QColor(QStringLiteral("#16a34a"))},
        {QStringLiteral("yellow"), QColor(QStringLiteral("#ca8a04"))},
        {QStringLiteral("orange"), QColor(QStringLiteral("#ea580c"))},
        {QStringLiteral("blue"), QColor(QStringLiteral("#2563eb"))},
        {QStringLiteral("magenta"), QColor(QStringLiteral("#a21caf"))},
        {QStringLiteral("cyan"), QColor(QStringLiteral("#0891b2"))},
    };
    return colors;
}

// 老主题和手写主题对个别颜色叫法不同；按 omarchy-theme-color 的顺序取第一个存在的别名。
const QList<QStringList> &aliases()
{
    static const QList<QStringList> aliases{
        {QStringLiteral("background"), QStringLiteral("bg"), QStringLiteral("color0")},
        {QStringLiteral("foreground"), QStringLiteral("fg"), QStringLiteral("color7")},
        {QStringLiteral("red"), QStringLiteral("color1")},
        {QStringLiteral("green"), QStringLiteral("color2")},
        {QStringLiteral("yellow"), QStringLiteral("color3")},
        {QStringLiteral("blue"), QStringLiteral("color4")},
        {QStringLiteral("magenta"), QStringLiteral("color5"), QStringLiteral("purple")},
        {QStringLiteral("cyan"), QStringLiteral("color6")},
        {QStringLiteral("muted"), QStringLiteral("color8"), QStringLiteral("dark_foreground")},
        {QStringLiteral("selection"), QStringLiteral("selection_background"), QStringLiteral("color8"), QStringLiteral("background")},
        {QStringLiteral("orange"), QStringLiteral("yellow")},
    };
    return aliases;
}

double luminance(const QColor &c)
{
    auto linear = [](double v) { return v <= .04045 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4); };
    return .2126 * linear(c.redF()) + .7152 * linear(c.greenF()) + .0722 * linear(c.blueF());
}

QColor blend(const QColor &a, const QColor &b, double t)
{
    return QColor::fromRgbF(a.redF() * (1 - t) + b.redF() * t,
                             a.greenF() * (1 - t) + b.greenF() * t,
                             a.blueF() * (1 - t) + b.blueF() * t);
}

QString hex(const QColor &c)
{
    return c.name(QColor::HexRgb);
}

} // namespace

Theme::Theme(const QString &directory, QObject *parent, const QString &hyprctl, const QString &hyprlandEvents)
    : QObject(parent)
    , m_directory(directory.isEmpty() ? QDir::homePath() + QStringLiteral("/.local/state/omarchy/current") : directory)
    , m_shellToml(directory.isEmpty() ? QDir::homePath() + QStringLiteral("/.config/omarchy/shell.toml")
                                      : directory + QStringLiteral("/shell.toml"))
{
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(80);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { m_debounce.start(); });
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this] { m_debounce.start(); });
    connect(&m_debounce, &QTimer::timeout, this, &Theme::reload);

    // 圆角跟着 Hyprland 实际生效的 decoration:rounding 走（主题和用户配置都可能改它），
    // 所以问 hyprctl；没有 Hyprland 时保持尖角，跟 Omarchy 默认一致。
    const bool hyprland = directory.isEmpty() && !qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE");
    m_hyprctl = !hyprctl.isEmpty() ? hyprctl : hyprland ? QStandardPaths::findExecutable(QStringLiteral("hyprctl")) : QString();
    m_roundingTimeout.setSingleShot(true);
    m_roundingTimeout.setInterval(500);
    connect(&m_roundingTimeout, &QTimer::timeout, &m_roundingProcess, &QProcess::kill);
    connect(&m_roundingProcess, &QProcess::errorOccurred, this, [this] { m_roundingTimeout.stop(); });
    connect(&m_roundingProcess, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        m_roundingTimeout.stop();
        const auto value = QJsonDocument::fromJson(m_roundingProcess.readAllStandardOutput()).object().value(QStringLiteral("int"));
        if (code == 0 && status == QProcess::NormalExit && value.isDouble() && value.toInt(-1) >= 0) {
            m_hyprRadius = value.toInt();
            // 设置里覆盖了圆角时不改生效值，但记住 Hyprland 的原始值，取消覆盖后立刻可用。
            if (m_radiusOverride < 0 && m_hyprRadius != m_radius) {
                m_radius = m_hyprRadius;
                emit changed();
            }
        }
        if (m_roundingAgain) {
            m_roundingAgain = false;
            refreshRounding();
        }
    });

    // Hyprland 在配置重载后会在事件套接字上喊一声 configreloaded（新值已生效），
    // 那时候再问，不轮询。
    const QString events = !hyprlandEvents.isEmpty() ? hyprlandEvents
                         : hyprland ? qEnvironmentVariable("XDG_RUNTIME_DIR") + QStringLiteral("/hypr/")
                                          + qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE") + QStringLiteral("/.socket2.sock")
                                    : QString();
    connect(&m_events, &QLocalSocket::readyRead, this, [this] {
        while (m_events.canReadLine())
            if (m_events.readLine().startsWith("configreloaded>>"))
                refreshRounding();
    });
    connect(&m_events, &QLocalSocket::connected, this, [this] {
        refreshRounding();
    });
    m_reconnect.setSingleShot(true);
    m_reconnect.setInterval(1000);
    connect(&m_events, &QLocalSocket::disconnected, &m_reconnect, qOverload<>(&QTimer::start));
    connect(&m_events, &QLocalSocket::errorOccurred, &m_reconnect, qOverload<>(&QTimer::start));
    connect(&m_reconnect, &QTimer::timeout, this, [this, events] {
        m_reconnect.setInterval(std::min(m_reconnect.interval() * 2, 60000));
        m_events.abort();
        m_events.connectToServer(events, QIODevice::ReadOnly);
    });
    if (!events.isEmpty())
        m_events.connectToServer(events, QIODevice::ReadOnly);

    // 预览用：非 Hyprland 环境（比如 macOS 开发机）也能看圆角效果。
    bool radiusEnv = false;
    if (const int r = qEnvironmentVariableIntValue("OMART_RADIUS", &radiusEnv); radiusEnv && r >= 0) {
        m_hyprRadius = r;
        m_radius = r;
    } else {
        refreshRounding();
    }

    reload();
}

Theme::~Theme()
{
    m_events.disconnect();
    m_roundingProcess.disconnect();
    if (m_roundingProcess.state() != QProcess::NotRunning) {
        m_roundingProcess.kill();
        m_roundingProcess.waitForFinished(1000);
    }
}

void Theme::refreshRounding()
{
    if (m_hyprctl.isEmpty())
        return;
    if (m_roundingProcess.state() != QProcess::NotRunning) {
        m_roundingAgain = true;
        return;
    }
    m_roundingProcess.start(m_hyprctl, {QStringLiteral("-j"), QStringLiteral("getoption"), QStringLiteral("decoration:rounding")});
    m_roundingTimeout.start();
}

// colors.toml 里每个 `key = "#rrggbb"`（带不带引号、带不带行尾注释都行），
// 以及主题是亮还是暗：`mode`、旁边的 light.mode 文件，都没有就看背景亮度。
Theme::Palette Theme::readThemeColors(const QString &path)
{
    Palette palette;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return palette;
    static const QRegularExpression entry(
        QStringLiteral(R"re(^\s*([a-z0-9_]+)\s*=\s*(["']?)(#[0-9a-fA-F]{6}|light|dark)\2\s*(#.*)?$)re"));
    QHash<QString, QString> modes;
    while (!file.atEnd()) {
        const auto match = entry.match(QString::fromUtf8(file.readLine()).trimmed());
        if (!match.hasMatch())
            continue;
        const QString key = match.captured(1);
        const QString value = match.captured(3);
        if (value.startsWith(QLatin1Char('#')))
            palette.colors.insert(key, QColor(value));
        else
            modes.insert(key, value);
    }
    for (const QStringList &names : aliases()) {
        for (const QString &name : names.mid(1)) {
            if (!palette.colors.contains(names.first()) && palette.colors.contains(name))
                palette.colors.insert(names.first(), palette.colors.value(name));
        }
    }

    QString mode = modes.value(QStringLiteral("mode"), modes.value(QStringLiteral("theme_type")));
    if (mode.isEmpty() && QFileInfo::exists(QFileInfo(path).absolutePath() + QStringLiteral("/light.mode")))
        mode = QStringLiteral("light");
    if (mode.isEmpty() && palette.colors.contains(QStringLiteral("background"))) {
        const QColor background = palette.colors.value(QStringLiteral("background"));
        mode = background.red() + background.green() + background.blue() > 382 ? QStringLiteral("light") : QStringLiteral("dark");
    }
    palette.light = mode == QLatin1String("light");
    return palette;
}

QColor Theme::color(const QString &key) const
{
    if (const auto it = m_colors.constFind(key); it != m_colors.constEnd())
        return *it;
    return fallbackColors().value(key, fallbackColors().value(QStringLiteral("foreground")));
}

// 黑或白，取决于哪个在强调色上读得清（WCAG 相对亮度）。
QColor Theme::accentForeground() const
{
    return luminance(accent()) > .179 ? QColor(QStringLiteral("black")) : QColor(QStringLiteral("white"));
}

void Theme::readTextSize()
{
    int size = 12; // `omarchy display text size` 的默认：12 px
    QFile f(m_shellToml);
    if (f.open(QIODevice::ReadOnly)) {
        bool inFont = false;
        static const QRegularExpression section(QStringLiteral(R"(^\s*\[([a-z0-9_-]+)\]\s*(#.*)?$)"));
        static const QRegularExpression basesize(QStringLiteral(R"(^\s*base-size\s*=\s*([0-9]+)\s*(#.*)?$)"));
        while (!f.atEnd()) {
            const QString line = QString::fromUtf8(f.readLine()).trimmed();
            const auto sm = section.match(line);
            if (sm.hasMatch()) {
                inFont = sm.captured(1) == QLatin1String("font");
                continue;
            }
            if (!inFont)
                continue;
            const auto bm = basesize.match(line);
            if (bm.hasMatch())
                size = bm.captured(1).toInt();
        }
    }
    size = qBound(8, size, 48);
    m_shellTextSize = size;
    applyTextSize();
}

// 生效字号：设置里固定了就用固定值（9..32），否则跟 shell.toml 的 base-size。
void Theme::applyTextSize()
{
    const int effective = m_textSizeOverride >= 0 ? m_textSizeOverride : m_shellTextSize;
    if (effective != m_textSize) {
        m_textSize = effective;
        emit changed();
    }
}

void Theme::setTextSizeOverride(int size)
{
    const int s = size < 0 ? -1 : qBound(9, size, 32);
    if (s == m_textSizeOverride)
        return;
    m_textSizeOverride = s;
    applyTextSize();
    emit changed();
}

// 生效圆角：设置里固定了就用固定值（0..24），否则跟 Hyprland 报告的 decoration:rounding。
void Theme::applyRadius()
{
    const int effective = m_radiusOverride >= 0 ? m_radiusOverride : m_hyprRadius;
    if (effective != m_radius) {
        m_radius = effective;
        emit changed();
    }
}

void Theme::setRadiusOverride(int radius)
{
    const int r = radius < 0 ? -1 : qMin(radius, 24);
    if (r == m_radiusOverride)
        return;
    m_radiusOverride = r;
    applyRadius();
    // 取消固定：重新问一次 Hyprland 实际生效的圆角（结果异步回来再更新）。
    if (m_radiusOverride < 0)
        refreshRounding();
    emit changed();
}

void Theme::setThemeMode(const QString &mode)
{
    const QString m = mode.trimmed().toLower();
    const QString t = (m == QLatin1String("dark") || m == QLatin1String("light")) ? m : QStringLiteral("auto");
    if (t == m_themeMode)
        return;
    m_themeMode = t;
    reload();
    emit changed();
}

void Theme::rebuildDerived()
{
    const QColor bg = color(QStringLiteral("background"));
    const QColor fg = color(QStringLiteral("foreground"));
    QColor accentColor = color(QStringLiteral("accent"));
    if (luminance(accentColor) < 0.25 && !m_light)
        accentColor = accentColor.lighter(160);
    const QColor danger = color(QStringLiteral("red"));
    const QColor ok = color(QStringLiteral("green"));
    const QColor warn = color(QStringLiteral("yellow"));

    QVariantMap m;
    m.insert(QStringLiteral("bg"), hex(bg));
    m.insert(QStringLiteral("bgAlt"), hex(blend(bg, fg, 0.03)));
    m.insert(QStringLiteral("card"), hex(blend(bg, fg, 0.055)));
    m.insert(QStringLiteral("cardHover"), hex(blend(bg, fg, 0.10)));
    m.insert(QStringLiteral("chip"), hex(blend(bg, fg, 0.12)));
    m.insert(QStringLiteral("border"), hex(blend(bg, fg, 0.17)));
    m.insert(QStringLiteral("borderStrong"), hex(blend(bg, fg, 0.28)));
    m.insert(QStringLiteral("fg"), hex(fg));
    m.insert(QStringLiteral("fgMuted"), hex(blend(fg, bg, 0.35)));
    m.insert(QStringLiteral("fgDim"), hex(blend(fg, bg, 0.55)));
    m.insert(QStringLiteral("accent"), hex(accentColor));
    m.insert(QStringLiteral("accentHover"), hex(blend(accentColor, fg, 0.18)));
    m.insert(QStringLiteral("accentSoft"), hex(blend(bg, accentColor, 0.22)));
    m.insert(QStringLiteral("accentText"), hex(accentForeground()));
    m.insert(QStringLiteral("danger"), hex(danger));
    m.insert(QStringLiteral("warn"), hex(warn));
    m.insert(QStringLiteral("ok"), hex(ok));
    m.insert(QStringLiteral("dangerSoft"), hex(blend(bg, danger, 0.22)));
    m.insert(QStringLiteral("warnSoft"), hex(blend(bg, warn, 0.22)));
    m.insert(QStringLiteral("selection"), hex(color(QStringLiteral("selection"))));
    m.insert(QStringLiteral("muted"), hex(color(QStringLiteral("muted"))));
    m_derived = m;
}

void Theme::watch()
{
    // 换主题会替换符号链接和文件，所以连父目录一起盯着；盯最近一个存在的祖先，
    // 这样之后才装 Omarchy 也不用重启。
    QString ancestor = m_directory;
    while (!QFileInfo::exists(ancestor) && ancestor != QLatin1String("/"))
        ancestor = QFileInfo(ancestor).absolutePath();
    QStringList candidates{ancestor, QFileInfo(ancestor).absolutePath(), m_directory,
                           m_directory + QStringLiteral("/theme"),
                           m_directory + QStringLiteral("/theme/colors.toml"),
                           QFileInfo(m_shellToml).absolutePath(), m_shellToml};
    candidates.removeDuplicates();
    candidates.removeAll(QString());
    QStringList wanted;
    for (const QString &path : candidates) {
        if (QFileInfo::exists(path))
            wanted << path;
    }

    // 只在监视的路径集合真的变了才动 QFileSystemWatcher：先 remove 再 add 会再产生
    // 一轮文件事件，于是 reload → watch → reload 空转（没装 Omarchy 时祖先目录是家
    // 目录，家目录里任何写入——比如 HTTP 磁盘缓存——都会启动这个循环，常驻 CPU 不再为 0）。
    QStringList watched = m_watcher.files() + m_watcher.directories();
    std::sort(wanted.begin(), wanted.end());
    std::sort(watched.begin(), watched.end());
    if (wanted == watched)
        return;
    if (!watched.isEmpty())
        m_watcher.removePaths(m_watcher.files() + m_watcher.directories());
    for (const QString &path : wanted) {
        if (!m_watcher.files().contains(path) && !m_watcher.directories().contains(path))
            m_watcher.addPath(path);
    }
}

void Theme::reload()
{
    watch();

    const Palette palette = readThemeColors(m_directory + QStringLiteral("/theme/colors.toml"));
    const bool omarchyPalette = !palette.colors.isEmpty();

    // auto：跟 Omarchy 的主题文件（没有就深色兜底）；设置里强制 dark/light 时用内置兜底调色板。
    QHash<QString, QColor> colors;
    bool light = false;
    bool fromOmarchy = false;
    QString themeName = QStringLiteral("dark");
    if (m_themeMode == QLatin1String("dark") || m_themeMode == QLatin1String("light")) {
        light = m_themeMode == QLatin1String("light");
        colors = light ? fallbackLightColors() : fallbackColors();
        themeName = m_themeMode;
    } else {
        fromOmarchy = omarchyPalette;
        light = fromOmarchy ? palette.light : false;
        colors = palette.colors;
        if (fromOmarchy) {
            const QFileInfo link(m_directory + QStringLiteral("/theme"));
            if (link.isSymLink())
                themeName = QFileInfo(link.symLinkTarget()).fileName();
            else
                themeName = QStringLiteral("custom");
        }
    }

    const bool colorsChanged = colors != m_colors || light != m_light || fromOmarchy != m_fromOmarchy
        || themeName != m_name;
    m_fromOmarchy = fromOmarchy;
    m_light = light;
    m_name = themeName;
    m_colors = colors;
    rebuildDerived();
    readTextSize();
    if (colorsChanged)
        emit changed();
}
