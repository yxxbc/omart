#include "catalogparser.h"

#include <QDate>
#include <QDateTime>

namespace {

struct Cursor {
    const char *p = nullptr;
    const char *end = nullptr;
};

inline void skipWs(Cursor &c)
{
    while (c.p < c.end) {
        const char ch = *c.p;
        if (ch == ' ' || ch == '\n' || ch == '\r' || ch == '\t')
            ++c.p;
        else
            break;
    }
}

inline quint16 hex4(const char *s)
{
    quint16 v = 0;
    for (int i = 0; i < 4; ++i) {
        const char ch = s[i];
        v = quint16(v << 4);
        if (ch >= '0' && ch <= '9')
            v = quint16(v | (ch - '0'));
        else if (ch >= 'a' && ch <= 'f')
            v = quint16(v | (ch - 'a' + 10));
        else if (ch >= 'A' && ch <= 'F')
            v = quint16(v | (ch - 'A' + 10));
    }
    return v;
}

bool readString(Cursor &c, QString &out)
{
    skipWs(c);
    if (c.p >= c.end || *c.p != '"')
        return false;
    ++c.p;
    const char *start = c.p;
    const char *q = start;
    while (q < c.end && *q != '"' && *q != '\\')
        ++q;
    if (q < c.end && *q == '"') {
        // Fast path: the string has no escapes, so it is a plain UTF-8 slice.
        out = QString::fromUtf8(start, int(q - start));
        c.p = q + 1;
        return true;
    }

    QByteArray buf;
    buf.reserve(int(c.end - start));
    c.p = start;
    while (c.p < c.end) {
        const char ch = *c.p++;
        if (ch == '"') {
            out = QString::fromUtf8(buf);
            return true;
        }
        if (ch != '\\') {
            buf.append(ch);
            continue;
        }
        if (c.p >= c.end)
            return false;
        const char e = *c.p++;
        switch (e) {
        case '"': buf.append('"'); break;
        case '\\': buf.append('\\'); break;
        case '/': buf.append('/'); break;
        case 'b': buf.append('\b'); break;
        case 'f': buf.append('\f'); break;
        case 'n': buf.append('\n'); break;
        case 'r': buf.append('\r'); break;
        case 't': buf.append('\t'); break;
        case 'u': {
            if (c.end - c.p < 4)
                return false;
            const quint16 unit = hex4(c.p);
            c.p += 4;
            uint cp = unit;
            if (unit >= 0xD800 && unit <= 0xDBFF && c.end - c.p >= 6 && c.p[0] == '\\' && c.p[1] == 'u') {
                const quint16 low = hex4(c.p + 2);
                if (low >= 0xDC00 && low <= 0xDFFF) {
                    c.p += 6;
                    cp = 0x10000u + ((uint(unit) - 0xD800u) << 10) + (uint(low) - 0xDC00u);
                }
            }
            buf.append(QString::fromUcs4(&cp, 1).toUtf8());
            break;
        }
        default:
            return false;
        }
    }
    return false;
}

bool readNumber(Cursor &c, double &out)
{
    skipWs(c);
    const char *start = c.p;
    while (c.p < c.end) {
        const char ch = *c.p;
        if ((ch >= '0' && ch <= '9') || ch == '-' || ch == '+' || ch == '.' || ch == 'e' || ch == 'E')
            ++c.p;
        else
            break;
    }
    if (c.p == start)
        return false;
    bool ok = false;
    out = QByteArray(start, int(c.p - start)).toDouble(&ok);
    return ok;
}

bool readBool(Cursor &c, bool &out)
{
    skipWs(c);
    if (c.end - c.p >= 4 && c.p[0] == 't' && c.p[1] == 'r' && c.p[2] == 'u' && c.p[3] == 'e') {
        c.p += 4;
        out = true;
        return true;
    }
    if (c.end - c.p >= 5 && c.p[0] == 'f' && c.p[1] == 'a' && c.p[2] == 'l' && c.p[3] == 's' && c.p[4] == 'e') {
        c.p += 5;
        out = false;
        return true;
    }
    return false;
}

bool skipValue(Cursor &c);

bool skipContainer(Cursor &c, char open, char close)
{
    ++c.p; // the open bracket
    skipWs(c);
    if (c.p < c.end && *c.p == close) {
        ++c.p;
        return true;
    }
    while (c.p < c.end) {
        if (open == '{') {
            QString key;
            if (!readString(c, key))
                return false;
            skipWs(c);
            if (c.p >= c.end || *c.p != ':')
                return false;
            ++c.p;
        }
        if (!skipValue(c))
            return false;
        skipWs(c);
        if (c.p < c.end && *c.p == ',') {
            ++c.p;
            continue;
        }
        if (c.p < c.end && *c.p == close) {
            ++c.p;
            return true;
        }
        return false;
    }
    return false;
}

bool skipValue(Cursor &c)
{
    skipWs(c);
    if (c.p >= c.end)
        return false;
    const char ch = *c.p;
    if (ch == '"') {
        QString tmp;
        return readString(c, tmp);
    }
    if (ch == '{')
        return skipContainer(c, '{', '}');
    if (ch == '[')
        return skipContainer(c, '[', ']');
    // true / false / null / number: anything up to the next delimiter.
    const char *start = c.p;
    while (c.p < c.end) {
        const char q = *c.p;
        if (q == ',' || q == '}' || q == ']' || q == ' ' || q == '\n' || q == '\r' || q == '\t')
            break;
        ++c.p;
    }
    return c.p > start;
}

bool readStringArray(Cursor &c, QStringList &out)
{
    skipWs(c);
    if (c.p >= c.end || *c.p != '[')
        return false;
    ++c.p;
    skipWs(c);
    if (c.p < c.end && *c.p == ']') {
        ++c.p;
        return true;
    }
    while (c.p < c.end) {
        QString s;
        if (!readString(c, s))
            return false;
        out << s;
        skipWs(c);
        if (c.p < c.end && *c.p == ',') {
            ++c.p;
            continue;
        }
        if (c.p < c.end && *c.p == ']') {
            ++c.p;
            return true;
        }
        return false;
    }
    return false;
}

qint64 msFromDate(const QString &s)
{
    QDateTime dt = QDateTime::fromString(s, Qt::ISODate);
    if (!dt.isValid()) {
        const QDate d = QDate::fromString(s, QStringLiteral("yyyy-MM-dd"));
        if (d.isValid())
            dt = d.startOfDay();
    }
    return dt.isValid() ? dt.toMSecsSinceEpoch() : 0;
}

bool parsePluginObject(Cursor &c, CatalogEntry &e)
{
    skipWs(c);
    if (c.p >= c.end || *c.p != '{')
        return false;
    ++c.p;
    skipWs(c);
    if (c.p < c.end && *c.p == '}') {
        ++c.p;
        return true;
    }
    while (c.p < c.end) {
        QString key;
        if (!readString(c, key))
            return false;
        skipWs(c);
        if (c.p >= c.end || *c.p != ':')
            return false;
        ++c.p;

        if (key == QLatin1String("tags")) {
            if (!readStringArray(c, e.tags))
                return false;
        } else if (key == QLatin1String("installAvailable")) {
            if (!readBool(c, e.installable))
                return false;
        } else if (key == QLatin1String("stars")) {
            double d = 0;
            if (!readNumber(c, d))
                return false;
            e.stars = int(d);
        } else if (key == QLatin1String("sourceType")) {
            QString v;
            if (!readString(c, v))
                return false;
            e.builtin = (v == QLatin1String("builtin"));
        } else if (key == QLatin1String("id") || key == QLatin1String("name") || key == QLatin1String("description")
                   || key == QLatin1String("author") || key == QLatin1String("version") || key == QLatin1String("category")
                   || key == QLatin1String("kind") || key == QLatin1String("license") || key == QLatin1String("repo")
                   || key == QLatin1String("installCommand") || key == QLatin1String("installNote")
                   || key == QLatin1String("status") || key == QLatin1String("verificationStatus")
                   || key == QLatin1String("addedAt") || key == QLatin1String("repositoryUpdatedAt")
                   || key == QLatin1String("initials") || key == QLatin1String("previewThumbnail")
                   || key == QLatin1String("previewImage")) {
            QString v;
            if (!readString(c, v))
                return false;
            if (key == QLatin1String("id")) e.id = v;
            else if (key == QLatin1String("name")) e.name = v;
            else if (key == QLatin1String("description")) e.description = v;
            else if (key == QLatin1String("author")) e.author = v;
            else if (key == QLatin1String("version")) e.version = v;
            else if (key == QLatin1String("category")) e.category = v;
            else if (key == QLatin1String("kind")) e.kind = v;
            else if (key == QLatin1String("license")) e.license = v;
            else if (key == QLatin1String("repo")) e.repo = v;
            else if (key == QLatin1String("installCommand")) e.installCommand = v;
            else if (key == QLatin1String("installNote")) e.installNote = v;
            else if (key == QLatin1String("status")) e.status = v;
            else if (key == QLatin1String("verificationStatus")) e.verification = v;
            else if (key == QLatin1String("addedAt")) e.addedDate = v;
            else if (key == QLatin1String("repositoryUpdatedAt")) e.updatedAt = v;
            else if (key == QLatin1String("initials")) e.initials = v;
            else if (key == QLatin1String("previewThumbnail")) e.thumb = v;
            else if (key == QLatin1String("previewImage")) e.detail = v;
        } else {
            if (!skipValue(c))
                return false;
        }

        skipWs(c);
        if (c.p < c.end && *c.p == ',') {
            ++c.p;
            skipWs(c);
            continue;
        }
        if (c.p < c.end && *c.p == '}') {
            ++c.p;
            return true;
        }
        return false;
    }
    return false;
}

bool parsePluginsArray(Cursor &c, QVector<CatalogEntry> &out)
{
    skipWs(c);
    if (c.p >= c.end || *c.p != '[')
        return false;
    ++c.p;
    skipWs(c);
    if (c.p < c.end && *c.p == ']') {
        ++c.p;
        return true;
    }
    while (c.p < c.end) {
        CatalogEntry e;
        if (!parsePluginObject(c, e))
            return false;
        if (!e.id.isEmpty()) {
            e.slug = e.id;
            if (e.name.isEmpty())
                e.name = e.id;
            e.addedMs = msFromDate(e.addedDate);
            e.updatedMs = msFromDate(e.updatedAt);
            e.lowerName = e.name.toLower();
            e.haystack = (e.name + QLatin1Char(' ') + e.id + QLatin1Char(' ') + e.author + QLatin1Char(' ')
                          + e.kind + QLatin1Char(' ') + e.category + QLatin1Char(' ') + e.description
                          + QLatin1Char(' ') + e.tags.join(QLatin1Char(' '))).toLower();
            out.push_back(e);
        }
        skipWs(c);
        if (c.p < c.end && *c.p == ',') {
            ++c.p;
            skipWs(c);
            continue;
        }
        if (c.p < c.end && *c.p == ']') {
            ++c.p;
            return true;
        }
        return false;
    }
    return false;
}

} // namespace

bool parseCatalogJson(const QByteArray &body, QVector<CatalogEntry> &out, QString *err)
{
    Cursor c{body.constData(), body.constData() + body.size()};
    skipWs(c);
    if (c.p >= c.end || *c.p != '{') {
        if (err)
            *err = QStringLiteral("catalog.json 不是 JSON 对象");
        return false;
    }
    ++c.p;
    while (c.p < c.end) {
        skipWs(c);
        if (c.p < c.end && *c.p == '}') {
            ++c.p;
            break;
        }
        QString key;
        if (!readString(c, key)) {
            if (err)
                *err = QStringLiteral("catalog.json 键解析失败");
            return false;
        }
        skipWs(c);
        if (c.p >= c.end || *c.p != ':') {
            if (err)
                *err = QStringLiteral("catalog.json 缺少冒号");
            return false;
        }
        ++c.p;
        if (key == QLatin1String("plugins")) {
            if (!parsePluginsArray(c, out)) {
                if (err)
                    *err = QStringLiteral("catalog.json plugins 数组解析失败");
                return false;
            }
        } else if (!skipValue(c)) {
            if (err)
                *err = QStringLiteral("catalog.json 顶层值解析失败");
            return false;
        }
        skipWs(c);
        if (c.p < c.end && *c.p == ',') {
            ++c.p;
            continue;
        }
        if (c.p < c.end && *c.p == '}') {
            ++c.p;
            break;
        }
    }
    out.reserve(out.size());
    return true;
}
