#include "startupinfo.h"
#include "version.h"

#include <degitx/sys/cpu.hpp>

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QStorageInfo>
#include <QSysInfo>

#ifdef _WIN32
#include <windows.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <sys/sysctl.h>
#else
#include <sys/sysinfo.h>
#endif

// Physical memory in bytes; 0 where the system does not say.
struct MemoryInfo {
    quint64 total = 0;
    quint64 available = 0;
};

static MemoryInfo memoryInfo()
{
    MemoryInfo info;
#ifdef _WIN32
    MEMORYSTATUSEX status {};
    status.dwLength = sizeof(status);
    if (GlobalMemoryStatusEx(&status)) {
        info.total = status.ullTotalPhys;
        info.available = status.ullAvailPhys;
    }
#elif defined(__APPLE__)
    uint64_t total = 0;
    size_t size = sizeof(total);
    if (sysctlbyname("hw.memsize", &total, &size, nullptr, 0) == 0)
        info.total = total;

    vm_size_t pageSize = 0;
    vm_statistics64_data_t stats {};
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    if (host_page_size(mach_host_self(), &pageSize) == KERN_SUCCESS
        && host_statistics64(mach_host_self(), HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&stats), &count)
            == KERN_SUCCESS)
        info.available = static_cast<quint64>(stats.free_count) * pageSize;
#else
    struct sysinfo status {};
    if (sysinfo(&status) == 0) {
        info.total = static_cast<quint64>(status.totalram) * status.mem_unit;
        info.available = static_cast<quint64>(status.freeram + status.bufferram) * status.mem_unit;
    }
#endif
    return info;
}

// Helper: human-readable size
static QString humanSize(qint64 bytes)
{
    if (bytes < 0)
        return "N/A";

    const char* units[] = { "B", "KB", "MB", "GB", "TB" };
    double size = bytes;
    int i = 0;
    while (size >= 1024.0 && i < 4) {
        size /= 1024.0;
        ++i;
    }
    return QString("%1 %2").arg(size, 0, 'f', i == 0 ? 0 : 2).arg(units[i]);
}

// Calculate the total size of a directory tree.
static qint64 directorySize(const QString& path)
{
    qint64 total = 0;
    QDir dir(path);
    if (!dir.exists())
        return 0;

    QDir::Filters filters = QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden;

    for (const QFileInfo& fi : dir.entryInfoList(filters)) {
        total += fi.size();
    }

    for (const QString& sub : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden)) {
        total += directorySize(path + "/" + sub);
    }

    return total;
}

void logStartupInfo(const QString& dataDirectory)
{
    qInfo() << "========== Startup Debug Info ==========";

    // ---- Application info ----
    qInfo() << "[App] Version:" << RATSSEARCH_VERSION_STRING << "(" << RATSSEARCH_GIT_DESCRIBE << ")";
    qInfo() << "[App] Qt version:" << qVersion();
    qInfo() << "[App] Executable:" << QCoreApplication::applicationFilePath();
    qInfo() << "[App] PID:" << QCoreApplication::applicationPid();

    // ---- System info ----
    const degitx::sys::CpuInfo& cpu = degitx::sys::cpu_info();
    const MemoryInfo memory = memoryInfo();

    qInfo() << "[System] OS:" << QSysInfo::prettyProductName() << QSysInfo::kernelVersion();
    qInfo() << "[System] Architecture:" << QSysInfo::currentCpuArchitecture();
    qInfo() << "[System] Hostname:" << QSysInfo::machineHostName();
    qInfo() << "[System] CPU:" << QString::fromStdString(cpu.brand) << "| Cores:" << cpu.physical_cores
            << "| Logical:" << cpu.logical_cpus;
    qInfo() << "[System] Memory: total" << memory.total / (1024 * 1024) << "MB"
            << "| available" << memory.available / (1024 * 1024) << "MB";

    // ---- Data directory info ----
    qInfo() << "[Data] Directory:" << dataDirectory;

    QDir dataDir(dataDirectory);
    if (dataDir.exists()) {
        QStorageInfo storage(dataDirectory);
        if (storage.isValid()) {
            qInfo() << "[Data] Volume:" << storage.rootPath() << "| Free:" << humanSize(storage.bytesFree())
                    << "| Total:" << humanSize(storage.bytesTotal());
        }

        qint64 dataDirSize = directorySize(dataDirectory);
        qInfo() << "[Data] Data dir size:" << humanSize(dataDirSize);
    } else {
        qInfo() << "[Data] Directory does not exist yet (will be created)";
    }

    // ---- Database files info ----
    QString dbPath = dataDirectory + "/database";
    QDir dbDir(dbPath);
    if (dbDir.exists()) {
        qint64 dbSize = directorySize(dbPath);
        qInfo() << "[Database] Path:" << dbPath;
        qInfo() << "[Database] Total size:" << humanSize(dbSize);

        // Report sizes of individual index directories
        for (const QString& sub : dbDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            qint64 subSize = directorySize(dbPath + "/" + sub);
            qInfo() << "[Database] Index" << sub << ":" << humanSize(subSize);
        }
    } else {
        qInfo() << "[Database] No database directory yet (first run?)";
    }

    // ---- Key config/log files ----
    auto logFileSize = [&](const QString& name, const QString& path) {
        QFileInfo fi(path);
        if (fi.exists()) {
            qInfo() << "[Files]" << name << ":" << humanSize(fi.size())
                    << "| Modified:" << fi.lastModified().toString(Qt::ISODate);
        }
    };

    logFileSize("Config", dataDirectory + "/rats.json");
    logFileSize("Sphinx conf", dataDirectory + "/sphinx.conf");
    logFileSize("searchd.log", dataDirectory + "/searchd.log");
    logFileSize("searchd.log.1", dataDirectory + "/searchd.log.1");
    // query.log is no longer configured; still listed so a leftover from an
    // older install is visible until Manticore::pruneLogs() removes it.
    logFileSize("query.log", dataDirectory + "/query.log");
    logFileSize("rats-search.log", dataDirectory + "/rats-search.log");

    qInfo() << "========================================";
}
