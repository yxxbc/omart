#pragma once

#include <QByteArray>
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
    Q_INVOKABLE void clearCache();

    // Blocking GET with retries for transient failures.
    QByteArray fetch(const QUrl &url, int *status = nullptr, QString *error = nullptr,
                     int retries = 3, int timeoutMs = 20000);

    static QString userAgent();

signals:
    void got(const QString &tag, const QByteArray &body);
    void failed(const QString &tag, const QString &error);

private:
    void request(const QString &url, const QString &tag, int attempt, bool haveStale = false,
                 const QByteArray &staleBody = QByteArray());
    void cacheStore(const QUrl &url, const QByteArray &body, const QString &etag);
    bool cacheLoad(const QUrl &url, QByteArray &body, QString &etag) const;
    QString cacheBase(const QUrl &url) const;

    QNetworkAccessManager m_nam;
};
