#pragma once

#include <QAbstractListModel>
#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QSet>
#include <QStringList>

#include "catalogentry.h"
#include "cataloghelper.h"

class Http;

// Browsable model over the catalog.
//
// 数据来自磁盘上的 SQLite 索引（由 omart-catalog 助手维护，见 cataloghelper.h），
// 模型本身不持有整张表：只存匹配数、分面、筛选状态和一个小行窗口缓存（按对齐的
// 块从助手取，每块 kBlockSize 行，最多留几块）。过滤/排序全部在助手进程的 SQL
// 里做，行按需读取；首次运行或目录更新时由 worker 线程解析 JSON 并重建索引。
class CatalogModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int total READ total NOTIFY countChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    Q_PROPERTY(QString updatedText READ updatedText NOTIFY loadedChanged)
    Q_PROPERTY(QVariantList categories READ categories NOTIFY facetsChanged)
    Q_PROPERTY(QVariantList kinds READ kinds NOTIFY facetsChanged)
    Q_PROPERTY(QString search READ search WRITE setSearch NOTIFY filtersChanged)
    Q_PROPERTY(QString category READ category WRITE setCategory NOTIFY filtersChanged)
    Q_PROPERTY(QString kind READ kind WRITE setKind NOTIFY filtersChanged)
    Q_PROPERTY(QString sort READ sortKey WRITE setSort NOTIFY filtersChanged)
    Q_PROPERTY(bool onlyInstalled READ onlyInstalled WRITE setOnlyInstalled NOTIFY filtersChanged)

public:
    enum Roles {
        IdRole = Qt::UserRole + 1,
        SlugRole,
        NameRole,
        SummaryRole,
        AuthorRole,
        VersionRole,
        CategoryRole,
        KindRole,
        TagsRole,
        StarsRole,
        DownloadsRole,
        RatingRole,
        InstallableRole,
        InstalledRole,
        ThumbRole,
        DetailRole,
        VerificationRole,
        InitialsRole,
        PageUrlRole,
        RepoRole,
        InstallCommandRole,
        InstallNoteRole,
    };

    explicit CatalogModel(Http *http, QObject *parent = nullptr);
    ~CatalogModel() override;

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return m_count; }
    int total() const { return m_total; }
    bool loading() const { return m_loading; }
    QString error() const { return m_error; }
    QString updatedText() const { return m_updatedText; }
    QVariantList categories() const { return m_categories; }
    QVariantList kinds() const { return m_kinds; }
    QString search() const { return m_search; }
    QString category() const { return m_category; }
    QString kind() const { return m_kind; }
    QString sortKey() const { return m_sort; }
    bool onlyInstalled() const { return m_onlyInstalled; }

    Q_INVOKABLE void reload();
    Q_INVOKABLE QVariantMap get(int row) const;
    // 设置 → Data：删掉 SQLite 索引和 ETag，重新拉目录 JSON 并建库（后台线程）。
    Q_INVOKABLE void resetIndex();
    void setInstalled(const QSet<QString> &ids);

    // Timings for --bench (milliseconds).
    int lastParseMs() const { return m_lastIndexMs; }            // worker 建索引总耗时（写 json + omart-catalog index）
    int lastBuildMs() const { return m_lastIndexReportedMs; }   // 助手报告的建库耗时（took_ms）
    int lastRebuildMs() const { return m_lastRebuildMs; }       // 一次 rebuild（query 往返 + 模型 reset）
    int lastOpenMs() const { return m_lastOpenMs; }             // 打开索引：起 serve + meta + facets
    int lastQueryMs() const { return m_lastQueryMs; }           // 最近一次 query 往返
    qint64 readyAtMs() const { return m_readyAtMs; }            // 第一次有数据的时间点（traceElapsedMs）
    QString dbPath() const { return CatalogHelper::dbPath(); }
    QString dbEtag() const { return m_etag; }
    QString builtAt() const { return m_builtAt; }           // meta.built_at 原始值（updatedText 是本地时间显示）
    int helperRequests() const { return m_helper.requestCount(); }
    qint64 helperRequestMs() const { return m_helper.requestMs(); }
    int helperRestarts() const { return m_helper.restartCount(); }

    void setSearch(const QString &v);
    void setCategory(const QString &v);
    void setKind(const QString &v);
    void setSort(const QString &v);
    void setOnlyInstalled(bool v);

signals:
    void countChanged();
    void loadingChanged();
    void errorChanged();
    void loadedChanged();
    void facetsChanged();
    void filtersChanged();
    void finished();

private:
    // 一块（kBlockSize 行）的缓存项；stamp 用来做 LRU 淘汰。
    struct RowBlock {
        QVector<CatalogEntry> rows;
        quint64 stamp = 0;
    };
    static constexpr int kBlockSize = 120;
    static constexpr int kMaxBlocks = 4;

    // 行号 → 条目（按需向助手要一块并缓存）；越界返回 nullptr。
    const CatalogEntry *rowEntry(int row) const;
    void syncInstalledToHelper() const;

    void rebuild();
    void performReset();
    void maybeRunQueuedReset();
    // 起好 serve 后：校验 meta.schema、读分面/总数/更新时间/ETag。索引不可用（schema
    // 不是 "1"、meta 缺失或为空）时返回 false，并删掉坏库等首次构建重做。
    bool applyFromHelper();
    void onGot(const QString &tag, const QByteArray &body);
    void onNotModified(const QString &tag);
    void onFailed(const QString &tag, const QString &error);

    Http *m_http = nullptr;
    // data()/get() 是 const，但会按需向助手 process 发请求，所以这里 mutable。
    mutable CatalogHelper m_helper;
    QSet<QString> m_installed;
    mutable bool m_installedDirty = false; // 已装集合变了但还没同步给助手
    QVariantList m_categories;
    QVariantList m_kinds;
    QString m_search, m_category, m_kind, m_sort = QStringLiteral("relevance");
    QString m_error;
    QString m_updatedText;
    QString m_builtAt;
    QString m_etag;
    bool m_loading = false;
    bool m_onlyInstalled = false;
    bool m_revalidating = false;
    bool m_resetQueued = false;   // 重建/请求还在飞时点了“重置索引”：收尾后立刻重置
    int m_count = 0;
    int m_total = 0;
    mutable QHash<int, RowBlock> m_blocks;
    mutable quint64 m_blockStamp = 0;
    int m_lastIndexMs = 0;
    int m_lastIndexReportedMs = 0;
    int m_lastRebuildMs = 0;
    int m_lastOpenMs = 0;
    int m_lastQueryMs = 0;
    qint64 m_readyAtMs = -1;
};
