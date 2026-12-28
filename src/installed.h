#pragma once

#include <QByteArray>
#include <QObject>
#include <QProcess>
#include <QSet>
#include <QVariantList>

// What is installed on this machine: reads `omarchy plugin list --json` and, as
// a fallback, the plugin folders under ~/.config/omarchy/plugins.
//
// refresh() 是异步的（QProcess 信号驱动，不阻塞 UI 线程）：命令跑完、目录扫完
// 才更新快照并发一次 changed()。count() 只统计用户安装的插件（shell 报的
// firstParty 是内置插件）；ids() 返回 shell 报的全部 id，目录/注册表靠它把
// 已安装的条目置灰。
class InstalledService : public QObject {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY changed)
    Q_PROPERTY(int allCount READ allCount NOTIFY changed)
    Q_PROPERTY(bool available READ available NOTIFY changed)
    Q_PROPERTY(QVariantList plugins READ plugins NOTIFY changed)

public:
    explicit InstalledService(QObject *parent = nullptr);

    Q_INVOKABLE void refresh();

    int count() const { return m_userCount; }
    int allCount() const { return m_ids.size(); }
    bool available() const { return m_available; }
    QVariantList plugins() const { return m_plugins; }
    QSet<QString> ids() const { return m_ids; }

signals:
    void changed();

private:
    void finishRefresh(const QByteArray &cliOutput, bool cliOk);

    QSet<QString> m_ids;
    QVariantList m_plugins;
    int m_userCount = 0;
    bool m_available = false;
    QProcess *m_proc = nullptr;
    QByteArray m_buf;
    int m_gen = 0;
};
