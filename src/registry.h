#pragma once

#include <QAbstractListModel>
#include <QHash>
#include <QJsonObject>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QVector>

class Http;

// Browsable model over the registry's read-only Browse API
// (plugins.omarchy.org/plugins.json — "so a native client can show everything
// the website shows without scraping HTML"). Search, sort, category and tag are
// answered server-side; the model pages through results.
class RegistryModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int total READ total NOTIFY countChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(bool more READ more NOTIFY moreChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    Q_PROPERTY(QString baseUrl READ baseUrl NOTIFY baseChanged)
    Q_PROPERTY(bool resolved READ resolved NOTIFY baseChanged)
    Q_PROPERTY(QVariantList categories READ categories NOTIFY taxonomyChanged)
    Q_PROPERTY(QVariantList stats READ stats NOTIFY taxonomyChanged)
    Q_PROPERTY(QString search READ search WRITE setSearch NOTIFY filtersChanged)
    Q_PROPERTY(QString category READ category WRITE setCategory NOTIFY filtersChanged)
    Q_PROPERTY(QString tag READ tag WRITE setTag NOTIFY filtersChanged)
    Q_PROPERTY(QString sort READ sortKey WRITE setSort NOTIFY filtersChanged)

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

    explicit RegistryModel(Http *http, QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return m_items.size(); }
    int total() const { return m_total; }
    bool loading() const { return m_loading; }
    bool more() const { return m_more; }
    QString error() const { return m_error; }
    QString baseUrl() const { return m_base; }
    bool resolved() const { return m_resolved; }
    QVariantList categories() const { return m_categories; }
    QVariantList stats() const { return m_stats; }
    QString search() const { return m_search; }
    QString category() const { return m_category; }
    QString tag() const { return m_tag; }
    QString sortKey() const { return m_sort; }

    Q_INVOKABLE void reload();
    Q_INVOKABLE void loadMore();
    Q_INVOKABLE QVariantMap get(int row) const;
    Q_INVOKABLE void requestDetail(const QString &publisher, const QString &name);

    void setInstalled(const QSet<QString> &ids);
    void setSearch(const QString &v);
    void setCategory(const QString &v);
    void setTag(const QString &v);
    void setSort(const QString &v);
    // 设置里的自定义注册表基址：空串 = 沿用自动探测（plugins.omarchy.org → plugins-2.omarchy.org）；
    // 非空 = 直接用这个基址，不再探测。之前加载过的话会立刻按新源重载。
    void setForcedBase(const QString &base);
    QString forcedBase() const { return m_forcedBase; }

signals:
    void countChanged();
    void loadingChanged();
    void moreChanged();
    void errorChanged();
    void baseChanged();
    void taxonomyChanged();
    void filtersChanged();
    void detailReady(const QVariantMap &detail);
    void detailFailed(const QString &slug, const QString &error);

private:
    void probe();
    void resolveBase(const QString &base);
    void loadPage(int page);
    void onGot(const QString &tag, const QByteArray &body);
    void onFailed(const QString &tag, const QString &error);
    void cacheDetail(const QString &slug, const QVariantMap &detail);

    Http *m_http = nullptr;
    QString m_base;
    QString m_forcedBase;       // 设置里的自定义基址（"https://…"，无尾斜杠）；空 = 自动探测
    bool m_reloadRequested = false; // reload() 至少被叫过一次（强制源变化时才知道要不要立刻重载）
    bool m_resolved = false;
    bool m_probing = false;
    bool m_pendingLoad = false;
    QVector<QJsonObject> m_items;
    QSet<QString> m_installed;
    QVariantList m_categories, m_stats;
    QString m_search, m_category, m_tag, m_sort = QStringLiteral("downloads");
    QString m_error;
    int m_total = 0;
    int m_nextPage = 1;
    bool m_more = false;
    bool m_loading = false;
    QTimer m_debounce;
    bool m_reloadQueued = false;
    int m_gen = 0;
    // 详情缓存：key 为 "publisher/name"，最多 kDetailCacheMax 条（LRU 顺序）。
    QHash<QString, QVariantMap> m_detailCache;
    QStringList m_detailOrder;
};
