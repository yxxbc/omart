#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVector>

#include "catalogentry.h"

// 目录的磁盘索引：对接外部助手 `omart-catalog`（Fujine 写的原生小程序，
// 内置 SQLite；源码在 tools/omart-catalog.fj，编译器生成的 C 在 tools/omart-catalog.c）。
//
// 助手有两种用法（行 JSON 协议，一问一答）：
//   omart-catalog index <catalog.json> <db.sqlite> [--etag <etag>]
//       解析 JSON 建库（写 <db>.tmp 再 rename，原子替换），打印 {"ok":...,"count":...}
//   omart-catalog serve <db.sqlite>
//       常驻进程，从 stdin 读请求行，stdout 回一行 JSON：
//       meta / facets / installed / query / ping
//
// 这里用 QProcess 常驻 `serve` 子进程，同步发一行收一行（超时 3 秒，出错自动重启
// 一次）。助手路径：环境变量 OMART_CATALOG_HELPER → 可执行文件旁的
// omart-catalog → PATH 里的 omart-catalog。数据库在 CacheLocation/catalog.sqlite。
class CatalogHelper : public QObject {
    Q_OBJECT
public:
    struct IndexResult {
        bool ok = false;
        QString error;
        int count = 0;
        int tookMs = 0; // 助手报告的建库耗时
        int wallMs = 0; // worker 里的墙钟总耗时（写 json + index + 清理）
    };
    struct Meta {
        bool ok = false;
        QString schema;
        QString etag;
        int count = 0;
        QString builtAt;
    };
    struct Facets {
        bool ok = false;
        int total = 0;
        QVariantList categories;
        QVariantList kinds;
    };
    struct QueryResult {
        bool ok = false;
        int total = 0; // 符合筛选条件的总行数（不受 offset/limit 影响）
        QVector<CatalogEntry> rows;
        QString error;
    };

    explicit CatalogHelper(QObject *parent = nullptr);
    ~CatalogHelper() override;

    static QString helperPath();
    static QString dbPath();
    static QString jsonTempPath(); // 首次构建时把 17 MB 正文落到的临时文件
    // 把 helper 行对象转成 CatalogEntry（字段名与 serve 的 "query" 响应对应）。
    static CatalogEntry entryFromJson(const QJsonObject &o);

    bool isServing() const { return m_serving; }
    bool dbExists() const;
    // 懒启动 `serve <db>`（DB 不存在/助手起不来返回 false）。
    bool ensureServe();
    void stopServe();

    Meta meta();
    Facets facets();
    bool setInstalled(const QStringList &ids);
    QueryResult query(const QString &q, const QString &sort, const QString &category, const QString &kind,
                      bool onlyInstalled, int offset, int limit);
    bool ping();

    // worker 线程里同步跑 `omart-catalog index ...`（会阻塞，不能在界面线程调）。
    static IndexResult indexFile(const QString &jsonPath, const QString &dbPath, const QString &etag);

    // --bench：往返次数与总耗时
    int requestCount() const { return m_requestCount; }
    qint64 requestMs() const { return m_requestMs; }
    int restartCount() const { return m_restarts; }

    // 子进程崩了/超时被重启（新进程的运行期状态是空的，比如 installed 集合）。
signals:
    void restarted();

private:
    bool startServe();
    bool transact(const QByteArray &payload, QJsonObject &reply, int timeoutMs);
    bool readLine(QByteArray &line, int timeoutMs);
    bool send(const QJsonObject &req, QJsonObject &reply, int timeoutMs = 3000);

    QProcess m_proc;
    bool m_serving = false;
    QByteArray m_buf;
    // 记住最近一次推给 serve 的已装集合：子进程重启后 startServe 会自动重发。
    QStringList m_installedIds;
    bool m_installedKnown = false;
    int m_requestCount = 0;
    qint64 m_requestMs = 0;
    int m_restarts = 0;
};
