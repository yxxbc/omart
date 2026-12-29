#include "registry.h"
#include "http.h"
#include "registryclient.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>
#include <QUrlQuery>

namespace {

const int kDetailCacheMax = 32;

QString prettyKind(const QString &slug)
{
    QString s = slug;
    s.replace(QLatin1Char('-'), QLatin1Char(' '));
    if (!s.isEmpty())
        s[0] = s[0].toUpper();
    return s;
}

QString initialsFor(const QString &name)
{
    const QString t = name.trimmed();
    if (t.isEmpty())
        return QStringLiteral("?");
    const QStringList parts = t.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (parts.size() >= 2)
        return (parts.first().left(1) + parts.at(1).left(1)).toUpper();
    return t.left(2).toUpper();
}

QVariantMap pluginMap(const QJsonObject &p)
{
    QVariantMap m;
    const QString id = p.value(QStringLiteral("id")).toString();
    const QString name = p.value(QStringLiteral("name")).toString(id);
    m.insert("id", id);
    m.insert("slug", p.value(QStringLiteral("full_name")).toString());
    m.insert("name", name);
    m.insert("summary", p.value(QStringLiteral("summary")).toString());
    m.insert("author", p.value(QStringLiteral("publisher")).toString());
    m.insert("publisher", p.value(QStringLiteral("publisher")).toString());
    m.insert("version", p.value(QStringLiteral("latest_version")).toString());
    m.insert("category", p.value(QStringLiteral("category")).toString());
    m.insert("categoryLabel", p.value(QStringLiteral("category_label")).toString());

    QStringList kindLabels;
    for (const QJsonValue &k : p.value(QStringLiteral("kinds")).toArray())
        kindLabels << prettyKind(k.toString());
    m.insert("kind", kindLabels.join(QStringLiteral(" · ")));

    QStringList tags;
    for (const QJsonValue &t : p.value(QStringLiteral("tags")).toArray())
        tags << t.toString();
    m.insert("tags", tags);

    const QJsonObject repo = p.value(QStringLiteral("repository")).toObject();
    m.insert("stars", repo.value(QStringLiteral("stars")).toInt());
    m.insert("repo", repo.value(QStringLiteral("url")).toString());

    const QJsonObject rating = p.value(QStringLiteral("rating")).toObject();
    m.insert("rating", rating.value(QStringLiteral("average")).toDouble());
    m.insert("ratingCount", rating.value(QStringLiteral("count")).toInt());
    m.insert("downloads", p.value(QStringLiteral("downloads")).toInt());

    const QJsonObject preview = p.value(QStringLiteral("preview")).toObject();
    const QJsonObject card = preview.value(QStringLiteral("card")).toObject();
    const QJsonObject detail = preview.value(QStringLiteral("detail")).toObject();
    m.insert("thumbnail", card.value(QStringLiteral("url")).toString());
    m.insert("detailImage", detail.value(QStringLiteral("url")).toString());

    m.insert("installable", p.value(QStringLiteral("installable")).toBool());
    m.insert("installCommand", p.value(QStringLiteral("install_command")).toString());
    m.insert("installNote", p.value(QStringLiteral("state")).toString());
    m.insert("verification", QStringLiteral("registry"));
    m.insert("initials", initialsFor(name));
    m.insert("pageUrl", p.value(QStringLiteral("url")).toString());
    m.insert("source", QStringLiteral("registry"));
    m.insert("builtin", false);
    m.insert("license", QString());
    return m;
}

} // namespace

RegistryModel::RegistryModel(Http *http, QObject *parent)
    : QAbstractListModel(parent), m_http(http)
{
    connect(m_http, &Http::got, this, &RegistryModel::onGot);
    connect(m_http, &Http::failed, this, &RegistryModel::onFailed);
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(300);
    connect(&m_debounce, &QTimer::timeout, this, [this]() {
        if (m_reloadQueued) {
            m_reloadQueued = false;
            reload();
        }
    });
    // 探测推迟到第一次 reload()：用户不打开注册表页就不发这个请求。
}

void RegistryModel::probe()
{
    // 设置里填了自定义注册表：不探测 plugins.omarchy.org，直接用这个基址。
    if (!m_forcedBase.isEmpty()) {
        resolveBase(m_forcedBase);
        return;
    }
    if (m_resolved || m_probing)
        return;
    m_probing = true;
    // The registry is the official successor to the static catalog; until it is
    // live on the main domain, the E2E staging deployment answers the API.
    m_http->getJson(QStringLiteral("https://plugins.omarchy.org/plugins.json?per_page=1"), QStringLiteral("probe"));
}

void RegistryModel::resolveBase(const QString &base)
{
    m_probing = false;
    // 探测结果回来时设置可能已经换了强制源：强制源永远优先。
    QString b = m_forcedBase.isEmpty() ? base : m_forcedBase;
    while (b.endsWith(QLatin1Char('/')))
        b.chop(1);
    m_base = b;
    m_resolved = true;
    emit baseChanged();
    if (m_pendingLoad) {
        m_pendingLoad = false;
        reload();
    }
}

void RegistryModel::setForcedBase(const QString &base)
{
    QString b = base.trimmed();
    while (b.endsWith(QLatin1Char('/')))
        b.chop(1);
    if (b == m_forcedBase)
        return;
    m_forcedBase = b;
    // 换了注册表源：之前解析出来的基址和已经拉到的页都作废，重新来。
    ++m_gen;
    m_probing = false;
    m_resolved = false;
    m_loading = false;
    m_more = false;
    m_base.clear();
    m_pendingLoad = false;
    m_reloadQueued = false;
    if (!m_items.isEmpty()) {
        beginResetModel();
        m_items.clear();
        endResetModel();
    }
    m_total = 0;
    m_nextPage = 1;
    m_error.clear();
    emit countChanged();
    emit moreChanged();
    emit errorChanged();
    emit loadingChanged();
    emit baseChanged();
    // 还没打开过注册表源就什么都不做（维持懒加载）：下次 reload() 才走新源。
    if (m_reloadRequested)
        reload();
}

void RegistryModel::onGot(const QString &tag, const QByteArray &body)
{
    if (tag == QLatin1String("probe")) {
        const QJsonDocument doc = QJsonDocument::fromJson(body);
        const bool looksRight = doc.isObject()
            && doc.object().contains(QStringLiteral("schema_version"))
            && (doc.object().contains(QStringLiteral("plugins")) || doc.object().contains(QStringLiteral("packages")));
        resolveBase(looksRight ? QStringLiteral("https://plugins.omarchy.org") : RegistryClient::defaultBaseUrl());
        return;
    }

    if (tag.startsWith(QLatin1String("reg-page:"))) {
        const QStringList parts = tag.split(QLatin1Char(':'));
        const int gen = parts.size() > 1 ? parts.at(1).toInt() : -1;
        const int page = parts.size() > 2 ? parts.at(2).toInt() : 1;
        if (gen != m_gen)
            return;

        QJsonParseError pe{};
        const QJsonDocument doc = QJsonDocument::fromJson(body, &pe);
        if (doc.isNull()) {
            m_loading = false;
            m_error = QStringLiteral("registry response could not be parsed: %1").arg(pe.errorString());
            emit loadingChanged();
            emit errorChanged();
            // 加载期间排队的重新加载不能丢，否则会卡在旧状态
            if (m_reloadQueued) {
                m_reloadQueued = false;
                reload();
            }
            return;
        }
        const QJsonObject root = doc.object();
        QJsonArray arr = root.value(QStringLiteral("plugins")).toArray();
        if (arr.isEmpty())
            arr = root.value(QStringLiteral("packages")).toArray();

        const int first = m_items.size();
        const int n = arr.size();
        if (n > 0) {
            beginInsertRows(QModelIndex(), first, first + n - 1);
            for (const QJsonValue &v : arr)
                m_items.push_back(v.toObject());
            endInsertRows();
        }

        const QJsonObject pageObj = root.value(QStringLiteral("page")).toObject();
        m_total = pageObj.value(QStringLiteral("total")).toInt(m_total);
        m_more = pageObj.value(QStringLiteral("more")).toBool(false);
        m_nextPage = page + 1;

        const QJsonObject tax = root.value(QStringLiteral("taxonomy")).toObject();
        if (page == 1) {
            m_categories.clear();
            for (const QJsonValue &cv : tax.value(QStringLiteral("categories")).toArray()) {
                const QJsonObject c = cv.toObject();
                QVariantMap m;
                m.insert("value", c.value(QStringLiteral("slug")).toString());
                m.insert("label", c.value(QStringLiteral("label")).toString());
                m.insert("count", c.value(QStringLiteral("count")).toInt());
                m_categories.append(m);
            }
            const QJsonObject statsObj = root.value(QStringLiteral("stats")).toObject();
            m_stats.clear();
            const QVariantMap pluginStat{{QStringLiteral("label"), QStringLiteral("Plugins")},
                                         {QStringLiteral("value"), statsObj.value(QStringLiteral("plugins")).toInt()}};
            m_stats.append(pluginStat);
            m_stats.append(QVariantMap{{QStringLiteral("label"), QStringLiteral("Publishers")},
                                       {QStringLiteral("value"), statsObj.value(QStringLiteral("publishers")).toInt()}});
            m_stats.append(QVariantMap{{QStringLiteral("label"), QStringLiteral("Downloads")},
                                       {QStringLiteral("value"), statsObj.value(QStringLiteral("downloads")).toInt()}});
            emit taxonomyChanged();
        }
        m_loading = false;
        emit loadingChanged();
        emit countChanged();
        emit moreChanged();
        emit errorChanged();
        // 这一页已落地：把加载期间排队的 reload 立刻补上（generation 已在排队时递增）。
        if (m_reloadQueued) {
            m_reloadQueued = false;
            reload();
        }
        return;
    }

    if (tag.startsWith(QLatin1String("detail:"))) {
        const QString slug = tag.mid(7);
        QJsonParseError pe{};
        const QJsonDocument doc = QJsonDocument::fromJson(body, &pe);
        if (!doc.isObject()) {
            emit detailFailed(slug, QStringLiteral("could not parse the plugin details"));
            return;
        }
        const QJsonObject root = doc.object();
        const QJsonObject plugin = root.value(QStringLiteral("plugin")).toObject();
        if (plugin.isEmpty()) {
            emit detailFailed(slug, QStringLiteral("the registry has no such plugin"));
            return;
        }
        QVariantMap m = pluginMap(plugin);
        const QJsonObject publisher = root.value(QStringLiteral("publisher")).toObject();
        if (!publisher.isEmpty()) {
            const QString display = publisher.value(QStringLiteral("display_name")).toString();
            m.insert("author", display.isEmpty() ? publisher.value(QStringLiteral("name")).toString() : display);
            m.insert("publisherClaimed", publisher.value(QStringLiteral("claimed")).toBool());
        }
        m.insert("readme", plugin.value(QStringLiteral("readme")).toString());
        m.insert("notices", plugin.value(QStringLiteral("notices")).toArray().toVariantList());
        m.insert("versions", plugin.value(QStringLiteral("versions")).toArray().toVariantList());
        const QJsonObject latest = plugin.value(QStringLiteral("latest")).toObject();
        m.insert("license", latest.value(QStringLiteral("license")).toString());
        m.insert("capabilities", latest.value(QStringLiteral("capabilities")).toObject().toVariantMap());
        m.insert("latest", latest.toVariantMap());
        m.insert("installed", m_installed.contains(m.value("id").toString()));
        cacheDetail(slug, m);
        emit detailReady(m);
    }
}

void RegistryModel::onFailed(const QString &tag, const QString &error)
{
    if (tag == QLatin1String("probe")) {
        resolveBase(RegistryClient::defaultBaseUrl());
        return;
    }
    if (tag.startsWith(QLatin1String("reg-page:"))) {
        const QStringList parts = tag.split(QLatin1Char(':'));
        if (parts.size() > 1 && parts.at(1).toInt() != m_gen)
            return;
        m_loading = false;
        m_error = QStringLiteral("registry failed to load: %1").arg(error);
        emit loadingChanged();
        emit errorChanged();
        if (m_reloadQueued) {
            m_reloadQueued = false;
            reload();
        }
        return;
    }
    if (tag.startsWith(QLatin1String("detail:"))) {
        emit detailFailed(tag.mid(7), error);
    }
}

void RegistryModel::reload()
{
    m_reloadRequested = true;
    if (!m_resolved) {
        m_pendingLoad = true;
        probe();
        return;
    }
    if (m_loading) {
        // 有页请求在飞：记下来，等它的响应（成功/失败/解析失败）回来后立刻重载
        m_reloadQueued = true;
        return;
    }
    m_reloadQueued = false;
    ++m_gen;
    beginResetModel();
    m_items.clear();
    endResetModel();
    m_total = 0;
    m_more = false;
    m_nextPage = 1;
    m_error.clear();
    emit countChanged();
    emit moreChanged();
    emit errorChanged();
    loadPage(1);
}

void RegistryModel::loadMore()
{
    if (!m_more || m_loading || !m_resolved)
        return;
    loadPage(m_nextPage);
}

void RegistryModel::loadPage(int page)
{
    m_loading = true;
    emit loadingChanged();
    QUrl url(m_base + QStringLiteral("/plugins.json"));
    QUrlQuery q;
    if (!m_search.trimmed().isEmpty())
        q.addQueryItem(QStringLiteral("q"), m_search.trimmed());
    if (!m_sort.isEmpty())
        q.addQueryItem(QStringLiteral("sort"), m_sort);
    if (!m_category.isEmpty())
        q.addQueryItem(QStringLiteral("category"), m_category);
    if (!m_tag.isEmpty())
        q.addQueryItem(QStringLiteral("tag"), m_tag);
    q.addQueryItem(QStringLiteral("page"), QString::number(page));
    q.addQueryItem(QStringLiteral("per_page"), QStringLiteral("60"));
    url.setQuery(q);
    m_http->getJson(url.toString(), QStringLiteral("reg-page:%1:%2").arg(m_gen).arg(page));
}

int RegistryModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_items.size();
}

QHash<int, QByteArray> RegistryModel::roleNames() const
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

QVariant RegistryModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_items.size())
        return {};
    const QJsonObject p = m_items.at(index.row());
    switch (role) {
    case IdRole: return p.value(QStringLiteral("id")).toString();
    case SlugRole: return p.value(QStringLiteral("full_name")).toString();
    case NameRole: return p.value(QStringLiteral("name")).toString();
    case SummaryRole: return p.value(QStringLiteral("summary")).toString();
    case AuthorRole: return p.value(QStringLiteral("publisher")).toString();
    case VersionRole: return p.value(QStringLiteral("latest_version")).toString();
    case CategoryRole: return p.value(QStringLiteral("category_label")).toString();
    case KindRole: {
        QStringList labels;
        for (const QJsonValue &k : p.value(QStringLiteral("kinds")).toArray())
            labels << prettyKind(k.toString());
        return labels.join(QStringLiteral(" · "));
    }
    case TagsRole: {
        QStringList tags;
        for (const QJsonValue &t : p.value(QStringLiteral("tags")).toArray())
            tags << t.toString();
        return tags;
    }
    case StarsRole: return p.value(QStringLiteral("repository")).toObject().value(QStringLiteral("stars")).toInt();
    case DownloadsRole: return p.value(QStringLiteral("downloads")).toInt();
    case RatingRole: return p.value(QStringLiteral("rating")).toObject().value(QStringLiteral("average")).toDouble();
    case InstallableRole: return p.value(QStringLiteral("installable")).toBool();
    case InstalledRole: return m_installed.contains(p.value(QStringLiteral("id")).toString());
    case ThumbRole: return p.value(QStringLiteral("preview")).toObject().value(QStringLiteral("card")).toObject().value(QStringLiteral("url")).toString();
    case DetailRole: return p.value(QStringLiteral("preview")).toObject().value(QStringLiteral("detail")).toObject().value(QStringLiteral("url")).toString();
    case VerificationRole: return QStringLiteral("registry");
    case InitialsRole: return initialsFor(p.value(QStringLiteral("name")).toString());
    case PageUrlRole: return p.value(QStringLiteral("url")).toString();
    case RepoRole: return p.value(QStringLiteral("repository")).toObject().value(QStringLiteral("url")).toString();
    case InstallCommandRole: return p.value(QStringLiteral("install_command")).toString();
    case InstallNoteRole: return p.value(QStringLiteral("state")).toString();
    default: return {};
    }
}

QVariantMap RegistryModel::get(int row) const
{
    if (row < 0 || row >= m_items.size())
        return {};
    QVariantMap m = pluginMap(m_items.at(row));
    m.insert("installed", m_installed.contains(m.value("id").toString()));
    m.insert("license", QString());
    return m;
}

void RegistryModel::cacheDetail(const QString &slug, const QVariantMap &detail)
{
    if (slug.isEmpty() || detail.isEmpty())
        return;
    m_detailCache.insert(slug, detail);
    m_detailOrder.removeAll(slug);
    m_detailOrder.append(slug);
    while (m_detailOrder.size() > kDetailCacheMax) {
        const QString old = m_detailOrder.takeFirst();
        m_detailCache.remove(old);
    }
}

void RegistryModel::requestDetail(const QString &publisher, const QString &name)
{
    if (!m_resolved || publisher.isEmpty() || name.isEmpty())
        return;
    const QString slug = publisher + QLatin1Char('/') + name;

    // 同一张卡片重新点开：直接重发缓存里的详情，不再打网络（失败不缓存）。
    const auto it = m_detailCache.constFind(slug);
    if (it != m_detailCache.constEnd()) {
        QVariantMap m = it.value();
        m.insert(QStringLiteral("installed"), m_installed.contains(m.value(QStringLiteral("id")).toString()));
        emit detailReady(m);
        return;
    }

    const QString url = m_base + QStringLiteral("/plugins/") + publisher + QLatin1Char('/') + name + QStringLiteral(".json");
    m_http->getJson(url, QStringLiteral("detail:") + slug);
}

void RegistryModel::setInstalled(const QSet<QString> &ids)
{
    if (ids == m_installed)
        return;
    m_installed = ids;
    if (!m_items.isEmpty())
        emit dataChanged(index(0), index(m_items.size() - 1), {InstalledRole});
}

void RegistryModel::setSearch(const QString &v)
{
    if (m_search == v)
        return;
    m_search = v;
    emit filtersChanged();
    m_reloadQueued = true;
    m_debounce.start();
}

void RegistryModel::setCategory(const QString &v)
{
    if (m_category == v)
        return;
    m_category = v;
    emit filtersChanged();
    m_reloadQueued = true;
    m_debounce.start();
}

void RegistryModel::setTag(const QString &v)
{
    if (m_tag == v)
        return;
    m_tag = v;
    emit filtersChanged();
    m_reloadQueued = true;
    m_debounce.start();
}

void RegistryModel::setSort(const QString &v)
{
    if (m_sort == v)
        return;
    m_sort = v;
    emit filtersChanged();
    m_reloadQueued = true;
    m_debounce.start();
}
