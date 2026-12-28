#pragma once

#include <QAbstractListModel>
#include <QByteArray>
#include <QDateTime>
#include <QSet>
#include <QStringList>
#include <QVector>

class Http;

// One entry of the community plugin catalog (plugins.omarchy.org/catalog.json).
struct CatalogEntry {
    QString id, slug, name, description, author, version, category, kind, license, repo;
    QString installCommand, installNote, status, verification, addedDate, updatedAt, initials;
    QString thumb, detail;
    QStringList tags;
    int stars = 0;
    qint64 addedMs = 0;
    qint64 updatedMs = 0;
    bool installable = false;
    bool builtin = false;
};

// Browsable model over the catalog: holds every entry, and exposes a filtered,
// sorted view (search + category + kind + installed-only) to QML.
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

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    int count() const { return m_visible.size(); }
    int total() const { return m_all.size(); }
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
    void setInstalled(const QSet<QString> &ids);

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
    void rebuild();
    void ingest(const QVector<CatalogEntry> &entries);
    void onGot(const QString &tag, const QByteArray &body);
    void onFailed(const QString &tag, const QString &error);

    Http *m_http = nullptr;
    QVector<CatalogEntry> m_all;
    QVector<int> m_visible;
    QSet<QString> m_installed;
    QVariantList m_categories;
    QVariantList m_kinds;
    QString m_search, m_category, m_kind, m_sort = QStringLiteral("relevance");
    QString m_error;
    QString m_updatedText;
    bool m_loading = false;
    bool m_onlyInstalled = false;
};
