#pragma once

#include <QFile>
#include <QString>

#ifdef Q_OS_MACOS
#include <mach/mach.h>
#endif
#ifdef Q_OS_LINUX
#include <unistd.h>
#endif

// Resident set size of this process in MiB.
inline double processRssMb()
{
#ifdef Q_OS_MACOS
    mach_task_basic_info info{};
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS)
        return double(info.resident_size) / (1024.0 * 1024.0);
    return 0.0;
#elif defined(Q_OS_LINUX)
    QFile f(QStringLiteral("/proc/self/statm"));
    if (f.open(QIODevice::ReadOnly)) {
        const QList<QByteArray> parts = f.readAll().simplified().split(' ');
        if (parts.size() > 1)
            return double(parts.at(1).toLongLong()) * double(sysconf(_SC_PAGESIZE)) / (1024.0 * 1024.0);
    }
    return 0.0;
#else
    return 0.0;
#endif
}
