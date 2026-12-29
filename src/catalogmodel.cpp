#include "catalogmodel.h"
#include "rss.h"
#include "http.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QTimer>
#include <QUrl>
#include <cstdio>
#include <QtConcurrent>

namespace {

const QString kCatalogUrl = QStringLiteral("https://plugins.omarchy.org/catalog.json");
const QString kSiteBase = QStringLiteral("https://plugins.omarchy.org/");

// meta.built_at 是助手写库时的 now_s()（秒数，也兼容毫秒时间戳或 ISO 时间）；
// 统一成旧的 "MM-dd HH:mm" 本地时间。
QString formatBuiltAt(const QString &s)
{
    bool ok = false;
    const qint64 n = s.toLongLong(&ok);
    QDateTime dt;
    if (ok && n > 100000000000LL)
        dt = QDateTime::fromMSecsSinceEpoch(n);
    else if (ok && n > 100000000LL)
        dt = QDateTime::fromSecsSinceEpoch(n);
    else
        dt = QDateTime::fromString(s, Qt::ISODate);
    if (!dt.isValid())
        dt = QDateTime::currentDateTime();
    return dt.toLocalTime().toString(QStringLiteral("MM-dd HH:mm"));
}

} // namespace

CatalogModel::CatalogModel(Http *http, QObject *parent)
    : QAbstractListModel(parent), m_http(http)
{
    connect(m_http, &Http::got, this, &CatalogModel::onGot);
    connect(m_http, &Http::notModified, this, &CatalogModel::onNotModified);
    connect(m_http, &Http::failed, this, &CatalogModel::onFailed);
    // 助手重启后它的运行期 installed 集合是空的：标记为脏，下次查询前重新同步。
    connect(&m_helper, &CatalogHelper::restarted, this, [this]() { m_installedDirty = true; });
    // 重建/请求在飞时点了“Reset catalog index”：等这次收尾（一定发 finished）再重置。
    connect(this, &CatalogModel::finished, this, &CatalogModel::maybeRunQueuedReset);

    // 有磁盘索引就立刻可用：起 serve → meta + 分面 → 当前筛选第一块（顺便拿到匹配数）。
    // 没有索引（首次运行、版本升级或文件损坏）就等 reload() 走首次构建。
    QElapsedTimer t;
    t.start();
    if (m_helper.dbExists() && m_helper.ensureServe()) {
        if (applyFromHelper()) {
            m_lastOpenMs = int(t.elapsed());
            rebuild();
            m_readyAtMs = traceElapsedMs();
            // QML 在 engine.load 时才连上信号；已有索引时启动后没有别的 countChanged，
            // 这里排队补发一次，让 --row N 的自动打开详情等逻辑照旧工作。
            QTimer::singleShot(0, this, [this]() { emit countChanged(); });
        } else {
            // 索引版本不对/损坏/为空：已删库，交给 reload() 的首次构建路径。
            m_lastOpenMs = int(t.elapsed());
        }
    } else {
        m_lastOpenMs = int(t.elapsed());
    }
}

CatalogModel::~CatalogModel()
{
    m_helper.stopServe();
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
    return parent.isValid() ? 0 : m_count;
}

const CatalogEntry *CatalogModel::rowEntry(int row) const
{
    if (row < 0 || row >= m_count)
        return nullptr;
    const int blockIdx = row / kBlockSize;
    auto it = m_blocks.find(blockIdx);
    if (it == m_blocks.end()) {
        // 该块还没缓存：向助手要一块（offset 对齐到 kBlockSize 的整数倍）。
        syncInstalledToHelper();
        const CatalogHelper::QueryResult q = m_helper.query(m_search.trimmed(), m_sort, m_category,
                                                            m_kind, m_onlyInstalled, blockIdx * kBlockSize, kBlockSize);
        if (!q.ok || q.rows.isEmpty())
            return nullptr;
        if (m_blocks.size() >= kMaxBlocks) {
            // LRU：淘汰最久没碰过的一块，缓存始终只有几块。
            int oldest = -1;
            quint64 oldestStamp = ~quint64(0);
            for (auto bit = m_blocks.constBegin(); bit != m_blocks.constEnd(); ++bit) {
                if (bit.value().stamp < oldestStamp) {
                    oldestStamp = bit.value().stamp;
                    oldest = bit.key();
                }
            }
            if (oldest >= 0)
                m_blocks.remove(oldest);
        }
        RowBlock block;
        block.rows = q.rows;
        block.stamp = ++m_blockStamp;
        it = m_blocks.insert(blockIdx, block);
    }
    it->stamp = ++m_blockStamp;
    const int off = row - blockIdx * kBlockSize;
    if (off < 0 || off >= it->rows.size())
        return nullptr;
    return &it->rows.at(off);
}

QVariant CatalogModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid())
        return {};
    const CatalogEntry *ep = rowEntry(index.row());
    if (!ep)
        return {};
    const CatalogEntry &e = *ep;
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
    const CatalogEntry *ep = rowEntry(row);
    if (!ep)
        return m;
    const CatalogEntry &e = *ep;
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

void CatalogModel::syncInstalledToHelper() const
{
    if (!m_installedDirty || !m_helper.isServing())
        return;
    QStringList ids;
    ids.reserve(m_installed.size());
    for (const QString &id : m_installed)
        ids << id;
    if (m_helper.setInstalled(ids))
        m_installedDirty = false;
}

bool CatalogModel::applyFromHelper()
{
    const CatalogHelper::Meta meta = m_helper.meta();
    m_total = (meta.ok && meta.schema == QLatin1String("1")) ? meta.count : 0;
    if (m_total <= 0) {
        // Bad or outdated index: drop it so reload() takes the first-build path.
        m_helper.stopServe();
        QFile::remove(dbPath());
        m_etag.clear();
        m_builtAt.clear();
        m_updatedText.clear();
        m_categories.clear();
        m_kinds.clear();
        return false;
    }
    m_etag = meta.etag;
    m_builtAt = meta.builtAt;
    m_updatedText = formatBuiltAt(meta.builtAt);
    const CatalogHelper::Facets fc = m_helper.facets();
    if (fc.ok) {
        m_categories = fc.categories;
        m_kinds = fc.kinds;
        if (fc.total > 0)
            m_total = fc.total;
    }
    return true;
}

void CatalogModel::resetIndex()
{
    // 有请求/重建在飞：等它收尾（finished）再删库重建，免得 worker 还在写库。
    if (m_loading || m_revalidating) {
        m_resetQueued = true;
        return;
    }
    performReset();
}

void CatalogModel::maybeRunQueuedReset()
{
    if (!m_resetQueued)
        return;
    m_resetQueued = false;
    QTimer::singleShot(0, this, [this]() { resetIndex(); });
}

void CatalogModel::performReset()
{
    m_helper.stopServe();
    QFile::remove(dbPath());
    QFile::remove(CatalogHelper::jsonTempPath());
    m_etag.clear();
    m_builtAt.clear();
    m_updatedText.clear();
    m_categories.clear();
    m_kinds.clear();
    m_blocks.clear();
    m_error.clear();
    m_count = 0;
    m_total = 0;
    beginResetModel();
    endResetModel();
    m_installedDirty = true;
    emit countChanged();
    emit facetsChanged();
    emit loadedChanged();
    emit errorChanged();
    // 没有 ETag 了：条件请求拿回 200，worker 线程里重新拉 JSON、建 SQLite 索引。
    reload();
}

void CatalogModel::reload()
{
    if (m_loading || m_revalidating)
        return;
    const bool haveData = m_total > 0;
    m_revalidating = true;
    if (!m_error.isEmpty()) {
        m_error.clear();
        emit errorChanged();
    }
    if (!haveData) {
        m_loading = true;
        emit loadingChanged();
    }
    // 有索引时带上 meta 里的 ETag 做条件请求：304 什么都不用做；200 才重建索引。
    m_http->getJsonConditional(kCatalogUrl, QStringLiteral("catalog"), m_etag);
}

void CatalogModel::onGot(const QString &tag, const QByteArray &body)
{
    if (tag != QLatin1String("catalog"))
        return;
    m_revalidating = false;
    if (!m_loading) {
        m_loading = true;
        emit loadingChanged();
    }

    const QString etag = m_http->lastEtag(kCatalogUrl);
    const QString jsonPath = CatalogHelper::jsonTempPath();
    const QString dbPath = CatalogHelper::dbPath();

    auto *watcher = new QFutureWatcher<CatalogHelper::IndexResult>(this);
    connect(watcher, &QFutureWatcher<CatalogHelper::IndexResult>::finished, this, [this, watcher, etag]() {
        const CatalogHelper::IndexResult r = watcher->result();
        watcher->deleteLater();
        if (!r.ok) {
            m_loading = false;
            emit loadingChanged();
            // 已有索引数据时静默保留旧数据；完全没有数据才报错。
            if (m_total == 0) {
                m_error = r.error.isEmpty() ? QStringLiteral("Catalog is empty or could not be parsed")
                                            : QStringLiteral("Catalog index build failed: %1").arg(r.error);
                emit errorChanged();
            }
            emit finished();
            return;
        }
        m_lastIndexMs = r.wallMs;
        m_lastIndexReportedMs = r.tookMs;
        if (qEnvironmentVariableIsSet("OPS_TRACE_RSS"))
            fprintf(stderr, "[rss] after index build: %.1f MB\n", processRssMb());

        // 新库已原子替换：重启 serve（旧进程还拿着旧文件），重读 meta / 分面 / 第一块。
        QElapsedTimer ot;
        ot.start();
        m_etag = etag;
        m_helper.stopServe();
        if (!m_helper.ensureServe()) {
            m_lastOpenMs = int(ot.elapsed());
            m_loading = false;
            emit loadingChanged();
            if (m_total == 0) {
                m_error = QStringLiteral("Could not open the catalog index");
                emit errorChanged();
            }
            emit finished();
            return;
        }
        if (!applyFromHelper()) {
            m_lastOpenMs = int(ot.elapsed());
            m_loading = false;
            emit loadingChanged();
            m_error = QStringLiteral("Catalog index is invalid");
            emit errorChanged();
            emit finished();
            return;
        }
        m_lastOpenMs = int(ot.elapsed());
        m_installedDirty = true; // 新 serve 的已装集合是空的，rebuild 前会同步
        rebuild();
        if (m_readyAtMs < 0)
            m_readyAtMs = traceElapsedMs();
        m_loading = false;
        emit loadingChanged();
        emit facetsChanged();
        emit loadedChanged();
        emit finished();
    });
    // 写临时 JSON + 跑 omart-catalog index 全在 worker 线程（17 MB 正文不进界面线程）。
    watcher->setFuture(QtConcurrent::run([body, jsonPath, dbPath, etag]() {
        QElapsedTimer t;
        t.start();
        CatalogHelper::IndexResult r;
        QDir().mkpath(QFileInfo(dbPath).absolutePath());
        {
            QFile f(jsonPath);
            if (!f.open(QIODevice::WriteOnly)) {
                r.error = QStringLiteral("Could not write the temporary file: %1").arg(jsonPath);
                return r;
            }
            f.write(body);
            f.close();
        }
        r = CatalogHelper::indexFile(jsonPath, dbPath, etag);
        QFile::remove(jsonPath);
        r.wallMs = int(t.elapsed());
        return r;
    }));
}

void CatalogModel::onNotModified(const QString &tag)
{
    if (tag != QLatin1String("catalog"))
        return;
    m_revalidating = false;
    if (m_loading) {
        m_loading = false;
        emit loadingChanged();
    }
    emit finished();
}

void CatalogModel::onFailed(const QString &tag, const QString &error)
{
    if (tag != QLatin1String("catalog"))
        return;
    m_revalidating = false;
    if (m_total > 0) {
        // 有索引数据时网络失败不影响浏览：静默保留。
        if (m_loading) {
            m_loading = false;
            emit loadingChanged();
        }
        emit finished();
        return;
    }
    m_loading = false;
    m_error = QStringLiteral("Catalog load failed: %1").arg(error);
    emit loadingChanged();
    emit errorChanged();
    emit finished();
}

void CatalogModel::rebuild()
{
    QElapsedTimer rt;
    rt.start();
    m_blocks.clear();

    int count = 0;
    int queryMs = 0;
    QVector<CatalogEntry> firstBlock;
    if (m_helper.ensureServe()) {
        syncInstalledToHelper();
        QElapsedTimer qt;
        qt.start();
        // 一次 query 同时拿到匹配总数 + 第一块行（原来分开的 COUNT 和首页查询）。
        const CatalogHelper::QueryResult q = m_helper.query(m_search.trimmed(), m_sort, m_category,
                                                            m_kind, m_onlyInstalled, 0, kBlockSize);
        queryMs = int(qt.elapsed());
        if (q.ok) {
            count = q.total;
            firstBlock = q.rows;
        }
    }

    beginResetModel();
    m_count = count;
    if (!firstBlock.isEmpty()) {
        RowBlock block;
        block.rows = firstBlock;
        block.stamp = ++m_blockStamp;
        m_blocks.insert(0, block);
    }
    endResetModel();

    m_lastQueryMs = queryMs;
    m_lastRebuildMs = int(rt.elapsed());
    emit countChanged();
}

void CatalogModel::setInstalled(const QSet<QString> &ids)
{
    if (ids == m_installed)
        return;
    m_installed = ids;
    m_installedDirty = true;
    syncInstalledToHelper();
    if (m_count > 0)
        emit dataChanged(index(0), index(m_count - 1), {InstalledRole});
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
