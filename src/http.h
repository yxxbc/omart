#pragma once

#include <QByteArray>
#include <QHash>
#include <QNetworkAccessManager>
#include <QObject>
#include <QString>
#include <QUrl>

// Small HTTP layer for the store.
//
// Async requests (getJson) go through a disk cache keyed by URL with ETag
// revalidation, as the registry browse API asks for. Blocking fetches are used
// by the signed installer, which has to see the raw bytes before trusting them.
// Milliseconds since the process started (only for tracing).
qint64 traceElapsedMs();

class Http : public QObject {
    Q_OBJECT
public:
    explicit Http(QObject *parent = nullptr);

    // Async GET. Emits got(tag, body) or failed(tag, error).
    Q_INVOKABLE void getJson(const QString &url, const QString &tag);
    // Cache-first GET: emits the cached body at once (if any) and revalidates
    // in the background; a changed body is emitted a second time.
    Q_INVOKABLE void getJsonStale(const QString &url, const QString &tag);
    // 条件 GET（目录 SQLite 索引的重验证用）：带 If-None-Match 发请求，不写磁盘缓存
    // （大正文由目录索引自己存）。200 发 got(tag, body)，304 发 notModified(tag)，
    // 其它失败按瞬态错误重试后发 failed(tag, error)。
    Q_INVOKABLE void getJsonConditional(const QString &url, const QString &tag, const QString &etag);
    // 最近一次 200 响应里的 ETag（getJsonConditional 用）；没有返回空串。
    QString lastEtag(const QString &url) const;
    Q_INVOKABLE void clearCache();

    // Blocking GET with retries for transient failures.
    QByteArray fetch(const QUrl &url, int *status = nullptr, QString *error = nullptr,
                     int retries = 3, int timeoutMs = 20000);

    static QString userAgent();

signals:
    void got(const QString &tag, const QByteArray &body);
    void failed(const QString &tag, const QString &error);
    // getJsonConditional 收到 304：内容没变，无需重建。
    void notModified(const QString &tag);

private:
    void request(const QString &url, const QString &tag, int attempt, bool haveStale = false,
                 const QByteArray &staleBody = QByteArray());
    void requestConditional(const QString &url, const QString &tag, const QString &etag, int attempt);
    void cacheStore(const QUrl &url, const QByteArray &body, const QString &etag);
    bool cacheLoad(const QUrl &url, QByteArray &body, QString &etag) const;
    QString cacheBase(const QUrl &url) const;

    QNetworkAccessManager m_nam;
    QHash<QString, QString> m_lastEtag;
};
