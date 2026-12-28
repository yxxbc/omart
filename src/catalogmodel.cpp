#include "catalogmodel.h"
#include "http.h"

#include <QDate>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QMetaObject>
#include <QUrl>
#include <QtConcurrent>

namespace {

const QString kCatalogUrl = QStringLiteral("https://plugins.omarchy.org/catalog.json");
const QString kSiteBase = QStringLiteral("https://plugins.omarchy.org/");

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

QVector<CatalogEntry> parseCatalog(const QByteArray &body, QString *err)
{
    QVector<CatalogEntry> out;
    QJsonParseError pe{};
    const QJsonDocument doc = QJsonDocument::fromJson(body, &pe);
    if (doc.isNull()) {
        if (err)
            *err = QStringLiteral("catalog.json 解析失败: %1").arg(pe.errorString());
        return out;
    }
    const QJsonArray arr = doc.object().value(QStringLiteral("plugins")).toArray();
    out.reserve(arr.size());
    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        CatalogEntry e;
        e.id = o.value(QStringLiteral("id")).toString();
        if (e.id.isEmpty())
            continue;
        e.slug = e.id;
        e.name = o.value(QStringLiteral("name")).toString(e.id);
        e.description = o.value(QStringLiteral("description")).toString();
        e.author = o.value(QStringLiteral("author")).toString();
        e.version = o.value(QStringLiteral("version")).toString();
        e.category = o.value(QStringLiteral("category")).toString();
        e.kind = o.value(QStringLiteral("kind")).toString();
        e.license = o.value(QStringLiteral("license")).toString();
        e.repo = o.value(QStringLiteral("repo")).toString();
        e.installable = o.value(QStringLiteral("installAvailable")).toBool();
        e.installCommand = o.value(QStringLiteral("installCommand")).toString();
        e.installNote = o.value(QStringLiteral("installNote")).toString();
        e.status = o.value(QStringLiteral("status")).toString();
        e.verification = o.value(QStringLiteral("verificationStatus")).toString();
        e.addedDate = o.value(QStringLiteral("addedAt")).toString();
        e.updatedAt = o.value(QStringLiteral("repositoryUpdatedAt")).toString();
        e.initials = o.value(QStringLiteral("initials")).toString();
        e.thumb = o.value(QStringLiteral("previewThumbnail")).toString();
        e.detail = o.value(QStringLiteral("previewImage")).toString();
        e.stars = o.value(QStringLiteral("stars")).toInt();
        e.builtin = o.value(QStringLiteral("sourceType")).toString() == QLatin1String("builtin");
        e.addedMs = msFromDate(e.addedDate);
        e.updatedMs = msFromDate(e.updatedAt);
        const QJsonArray tags = o.value(QStringLiteral("tags")).toArray();
        for (const QJsonValue &t : tags)
            e.tags << t.toString();
        out.push_back(e);
    }
    return out;
}

} // namespace

CatalogModel::CatalogModel(Http *http, QObject *parent)
    : QAbstractListModel(parent), m_http(http)
{
    connect(m_http, &Http::got, this, &CatalogModel::onGot);
    connect(m_http, &Http::failed, this, &CatalogModel::onFailed);
}

QHash<int, QByteArray> CatalogModel::roleNames() const
{
    return {
        {IdRole, "id"},
        {SlugRole, "slug"},
        {NameRole, "name"},
        {SummaryRole, "summary"},
        {AuthorRole, "author"},
        {VersionRole, "version"},
        {CategoryRole, "category"},
        {KindRole, "kind"},
        {TagsRole, "tags"},
        {StarsRole, "stars"},
        {DownloadsRole, "downloads"},
        {RatingRole, "rating"},
        {InstallableRole, "installable"},
        {InstalledRole, "installed"},
        {ThumbRole, "thumbnail"},
        {DetailRole, "detailImage"},
        {VerificationRole, "verification"},
        {InitialsRole, "initials"},
        {PageUrlRole, "pageUrl"},
        {RepoRole, "repo"},
        {InstallCommandRole, "installCommand"},
        {InstallNoteRole, "installNote"},
    };
}

int CatalogModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_visible.size();
}

QVariant CatalogModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_visible.size())
        return {};
    const CatalogEntry &e = m_all.at(m_visible.at(index.row()));
    switch (role) {
    case IdRole: return e.id;
    case SlugRole: return e.slug;
    case NameRole: return e.name;
    case SummaryRole: return e.description;
    case AuthorRole: return e.author;
    case VersionRole: return e.version;
    case CategoryRole: return e.category;
    case KindRole: return e.kind;
    case TagsRole: return e.tags;
    case StarsRole: return e.stars;
    case DownloadsRole: return 0;
    case RatingRole: return 0.0;
    case InstallableRole: return e.installable;
    case InstalledRole: return m_installed.contains(e.id);
    case ThumbRole: return e.thumb.isEmpty() ? QString() : kSiteBase + e.thumb;
    case DetailRole: return e.detail.isEmpty() ? QString() : kSiteBase + e.detail;
    case VerificationRole: return e.verification;
    case InitialsRole: return e.initials;
    case PageUrlRole:
        return QStringLiteral("https://plugins.omarchy.org/plugin.html?id=")
            + QString::fromLatin1(QUrl::toPercentEncoding(e.id));
    case RepoRole: return e.repo;
    case InstallCommandRole: return e.installCommand;
    case InstallNoteRole: return e.installNote;
    default: return {};
    }
}

QVariantMap CatalogModel::get(int row) const
{
    QVariantMap m;
    if (row < 0 || row >= m_visible.size())
        return m;
    const CatalogEntry &e = m_all.at(m_visible.at(row));
    m.insert("id", e.id);
    m.insert("slug", e.slug);
    m.insert("name", e.name);
    m.insert("summary", e.description);
    m.insert("author", e.author);
    m.insert("version", e.version);
    m.insert("category", e.category);
    m.insert("kind", e.kind);
    m.insert("tags", e.tags);
    m.insert("stars", e.stars);
    m.insert("license", e.license);
    m.insert("repo", e.repo);
    m.insert("installable", e.installable);
    m.insert("installed", m_installed.contains(e.id));
    m.insert("thumbnail", e.thumb.isEmpty() ? QString() : kSiteBase + e.thumb);
    m.insert("detailImage", e.detail.isEmpty() ? QString() : kSiteBase + e.detail);
    m.insert("verification", e.verification);
    m.insert("initials", e.initials);
    m.insert("installCommand", e.installCommand);
    m.insert("installNote", e.installNote);
    m.insert("status", e.status);
    m.insert("builtin", e.builtin);
    m.insert("pageUrl", QStringLiteral("https://plugins.omarchy.org/plugin.html?id=")
                           + QString::fromLatin1(QUrl::toPercentEncoding(e.id)));
    m.insert("updatedAt", e.updatedAt);
    m.insert("source", QStringLiteral("catalog"));
    return m;
}

void CatalogModel::reload()
{
    if (m_loading)
        return;
    m_loading = true;
    m_error.clear();
    emit loadingChanged();
    emit errorChanged();
    m_http->getJson(kCatalogUrl, QStringLiteral("catalog"));
}

void CatalogModel::onGot(const QString &tag, const QByteArray &body)
{
    if (tag != QLatin1String("catalog"))
        return;

    auto *watcher = new QFutureWatcher<QVector<CatalogEntry>>(this);
    connect(watcher, &QFutureWatcher<QVector<CatalogEntry>>::finished, this, [this, watcher]() {
        const QVector<CatalogEntry> entries = watcher->result();
        watcher->deleteLater();
        m_loading = false;
        emit loadingChanged();
        if (entries.isEmpty()) {
            m_error = QStringLiteral("目录为空或解析失败");
            emit errorChanged();
            emit finished();
            return;
        }
        ingest(entries);
        m_updatedText = QDateTime::currentDateTime().toString(QStringLiteral("MM-dd HH:mm"));
        emit loadedChanged();
        emit finished();
    });
    // Parsing 16 MB of JSON off the UI thread.
    watcher->setFuture(QtConcurrent::run([body]() { return parseCatalog(body, nullptr); }));
}

void CatalogModel::onFailed(const QString &tag, const QString &error)
{
    if (tag != QLatin1String("catalog"))
        return;
    m_loading = false;
    m_error = QStringLiteral("目录加载失败: %1").arg(error);
    emit loadingChanged();
    emit errorChanged();
    emit finished();
}

void CatalogModel::ingest(const QVector<CatalogEntry> &entries)
{
    m_all = entries;

    QMap<QString, int> cats, kinds;
    for (const CatalogEntry &e : m_all) {
        if (!e.category.isEmpty())
            cats[e.category]++;
        if (!e.kind.isEmpty())
            kinds[e.kind]++;
    }
    m_categories.clear();
    {
        QVector<QPair<int, QString>> order;
        for (auto it = cats.cbegin(); it != cats.cend(); ++it)
            order.push_back({it.value(), it.key()});
        std::sort(order.begin(), order.end(), [](const auto &a, const auto &b) {
            return a.first != b.first ? a.first > b.first : a.second < b.second;
        });
        for (const auto &p : order) {
            QVariantMap m;
            m.insert("value", p.second);
            m.insert("count", p.first);
            m_categories.append(m);
        }
    }
    m_kinds.clear();
    {
        QVector<QPair<int, QString>> order;
        for (auto it = kinds.cbegin(); it != kinds.cend(); ++it)
            order.push_back({it.value(), it.key()});
        std::sort(order.begin(), order.end(), [](const auto &a, const auto &b) {
            return a.first != b.first ? a.first > b.first : a.second < b.second;
        });
        for (const auto &p : order) {
            QVariantMap m;
            m.insert("value", p.second);
            m.insert("count", p.first);
            m_kinds.append(m);
        }
    }
    rebuild();
    emit facetsChanged();
    emit countChanged();
}

void CatalogModel::rebuild()
{
    const QString q = m_search.trimmed().toLower();
    QVector<int> vis;
    vis.reserve(m_all.size());

    for (int i = 0; i < m_all.size(); ++i) {
        const CatalogEntry &e = m_all.at(i);
        if (!m_category.isEmpty() && e.category != m_category)
            continue;
        if (!m_kind.isEmpty() && e.kind != m_kind)
            continue;
        if (m_onlyInstalled && !m_installed.contains(e.id))
            continue;
        if (!q.isEmpty()) {
            const bool hit = e.name.toLower().contains(q) || e.id.toLower().contains(q)
                || e.author.toLower().contains(q) || e.description.toLower().contains(q)
                || e.kind.toLower().contains(q) || e.category.toLower().contains(q)
                || e.tags.join(QLatin1Char(' ')).toLower().contains(q);
            if (!hit)
                continue;
        }
        vis.push_back(i);
    }

    auto score = [this, &q](const CatalogEntry &e) {
        if (q.isEmpty())
            return e.stars;
        const QString n = e.name.toLower();
        int s = 0;
        if (n.startsWith(q))
            s = 4;
        else if (n.contains(q))
            s = 3;
        else if (e.id.toLower().contains(q))
            s = 2;
        else if (e.author.toLower().contains(q))
            s = 1;
        return s * 1000 + qMin(e.stars, 999);
    };

    const QString sort = m_sort;
    std::sort(vis.begin(), vis.end(), [this, sort, &score](int ia, int ib) {
        const CatalogEntry &a = m_all.at(ia);
        const CatalogEntry &b = m_all.at(ib);
        if (sort == QLatin1String("stars")) {
            if (a.stars != b.stars)
                return a.stars > b.stars;
        } else if (sort == QLatin1String("newest")) {
            if (a.addedMs != b.addedMs)
                return a.addedMs > b.addedMs;
        } else if (sort == QLatin1String("updated")) {
            if (a.updatedMs != b.updatedMs)
                return a.updatedMs > b.updatedMs;
        } else if (sort == QLatin1String("name")) {
            const int c = QString::compare(a.name, b.name, Qt::CaseInsensitive);
            if (c != 0)
                return c < 0;
        } else {
            const int sa = score(a), sb = score(b);
            if (sa != sb)
                return sa > sb;
        }
        const int c = QString::compare(a.name, b.name, Qt::CaseInsensitive);
        if (c != 0)
            return c < 0;
        return a.id < b.id;
    });

    beginResetModel();
    m_visible = vis;
    endResetModel();
    emit countChanged();
}

void CatalogModel::setInstalled(const QSet<QString> &ids)
{
    if (ids == m_installed)
        return;
    m_installed = ids;
    if (!m_visible.isEmpty())
        emit dataChanged(index(0), index(m_visible.size() - 1), {InstalledRole});
    if (m_onlyInstalled)
        rebuild();
}

void CatalogModel::setSearch(const QString &v)
{
    if (m_search == v)
        return;
    m_search = v;
    rebuild();
    emit filtersChanged();
}

void CatalogModel::setCategory(const QString &v)
{
    if (m_category == v)
        return;
    m_category = v;
    rebuild();
    emit filtersChanged();
}

void CatalogModel::setKind(const QString &v)
{
    if (m_kind == v)
        return;
    m_kind = v;
    rebuild();
    emit filtersChanged();
}

void CatalogModel::setSort(const QString &v)
{
    if (m_sort == v)
        return;
    m_sort = v;
    rebuild();
    emit filtersChanged();
}

void CatalogModel::setOnlyInstalled(bool v)
{
    if (m_onlyInstalled == v)
        return;
    m_onlyInstalled = v;
    rebuild();
    emit filtersChanged();
}
