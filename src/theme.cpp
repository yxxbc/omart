#include "theme.h"

#include <QColor>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

namespace {

QColor blend(const QColor &a, const QColor &b, double t)
{
    return QColor::fromRgbF(a.redF() * (1 - t) + b.redF() * t,
                             a.greenF() * (1 - t) + b.greenF() * t,
                             a.blueF() * (1 - t) + b.blueF() * t);
}

double luminance(const QColor &c)
{
    return 0.2126 * c.redF() + 0.7152 * c.greenF() + 0.0722 * c.blueF();
}

QString hex(const QColor &c)
{
    return c.name(QColor::HexRgb);
}

QVariantMap makeColors(const QMap<QString, QColor> &src)
{
    const QColor bg = src.value(QStringLiteral("background"), QColor(QStringLiteral("#101114")));
    const QColor fg = src.value(QStringLiteral("foreground"), QColor(QStringLiteral("#e4e4e7")));
    QColor accent = src.value(QStringLiteral("accent"), src.value(QStringLiteral("color4"), QColor(QStringLiteral("#7aa2f7"))));
    if (luminance(accent) < 0.25)
        accent = accent.lighter(160);

    const QColor danger = src.value(QStringLiteral("color1"), QColor(QStringLiteral("#e06c75")));
    const QColor ok = src.value(QStringLiteral("color2"), QColor(QStringLiteral("#98c379")));
    const QColor warn = src.value(QStringLiteral("color3"), QColor(QStringLiteral("#e5c07b")));

    QVariantMap m;
    m.insert("bg", hex(bg));
    m.insert("bgAlt", hex(blend(bg, fg, 0.03)));
    m.insert("card", hex(blend(bg, fg, 0.055)));
    m.insert("cardHover", hex(blend(bg, fg, 0.10)));
    m.insert("chip", hex(blend(bg, fg, 0.12)));
    m.insert("border", hex(blend(bg, fg, 0.17)));
    m.insert("borderStrong", hex(blend(bg, fg, 0.28)));
    m.insert("fg", hex(fg));
    m.insert("fgMuted", hex(blend(fg, bg, 0.35)));
    m.insert("fgDim", hex(blend(fg, bg, 0.55)));
    m.insert("accent", hex(accent));
    m.insert("accentHover", hex(blend(accent, fg, 0.18)));
    m.insert("accentSoft", hex(blend(bg, accent, 0.22)));
    m.insert("accentText", luminance(accent) > 0.55 ? QStringLiteral("#0b0c10") : QStringLiteral("#ffffff"));
    m.insert("danger", hex(danger));
    m.insert("warn", hex(warn));
    m.insert("ok", hex(ok));
    m.insert("dangerSoft", hex(blend(bg, danger, 0.22)));
    m.insert("warnSoft", hex(blend(bg, warn, 0.22)));
    return m;
}

} // namespace

Theme::Theme(QObject *parent)
    : QObject(parent)
{
    reload();
}

void Theme::reload()
{
    QMap<QString, QColor> src;
    m_fromOmarchy = false;
    m_name = QStringLiteral("dark");

    const QString dir = QDir::homePath() + QStringLiteral("/.config/omarchy/current/theme");
    QFile f(dir + QStringLiteral("/colors.toml"));
    if (f.open(QIODevice::ReadOnly)) {
        const QString text = QString::fromUtf8(f.readAll());
        static const QRegularExpression re(QStringLiteral("^\\s*([A-Za-z0-9_]+)\\s*=\\s*[\"']?(#[0-9A-Fa-f]{3,8})[\"']?"));
        for (const QString &line : text.split(QLatin1Char('\n'))) {
            if (line.trimmed().startsWith(QLatin1Char('#')))
                continue;
            const auto m = re.match(line);
            if (!m.hasMatch())
                continue;
            const QColor c(m.captured(2));
            if (c.isValid())
                src.insert(m.captured(1), c);
        }
        if (!src.isEmpty()) {
            m_fromOmarchy = true;
            const QFileInfo link(dir);
            if (link.isSymLink())
                m_name = QFileInfo(link.symLinkTarget()).fileName();
        }
    }

    m_colors = makeColors(src);
    emit changed();
}
