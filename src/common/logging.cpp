#include "common/logging.h"

// The one place above net/ that talks to librats' libraries directly: the logger is
// the process-wide sink Qt logging is routed into, not part of the P2P surface. No
// librats type crosses this boundary - the header above is plain types.
#pragma push_macro("emit")
#pragma push_macro("slots")
#pragma push_macro("signals")
#undef emit
#undef slots
#undef signals
#include <degitx/log/log.hpp>
#pragma pop_macro("signals")
#pragma pop_macro("slots")
#pragma pop_macro("emit")

#include <algorithm>
#include <cstdint>
#include <memory>
#include <mutex>
#include <utility>

namespace rats {
namespace common {

namespace {

namespace dlog = degitx::log;

DEGITX_LOG_CATEGORY(kLogApp, "RatsSearch");

// Per-file threshold: retention archives + the active file must fit the budget.
constexpr std::uint64_t perFileBytes(int totalMb)
{
    return static_cast<std::uint64_t>(totalMb) * 1024 * 1024 / (kLogRetentionCount + 1);
}

// The open log file. A sink's rotation threshold is fixed when it is opened, so
// changing the budget means opening the same file again.
struct LogFile {
    std::mutex mutex;
    std::string path; // empty until openLogFile()
    std::uint64_t maxSize = perFileBytes(kDefaultLogMaxSizeMb);
    std::shared_ptr<dlog::Sink> sink;
};

LogFile& logFile()
{
    static LogFile file;
    return file;
}

// With file.mutex held. The current sink is let go only once its successor is open:
// if that fails, logging goes on under the old threshold.
bool reopen(LogFile& file, const std::string& path, std::uint64_t maxSize, bool rotate)
{
    auto opened
        = dlog::file_sink(path, { .max_size = maxSize, .max_files = kLogRetentionCount, .rotate_on_open = rotate });
    if (!opened) {
        DEGITX_LOG_ERROR(kLogApp, "Cannot open the log file: {}", opened.error().message());
        return false;
    }
    if (file.sink) {
        dlog::remove_sink(*file.sink);
    }
    file.sink = std::move(*opened);
    dlog::add_sink(file.sink);
    return true;
}

} // namespace

void installConsoleLog()
{
    dlog::add_sink(dlog::console_sink({ .stream = dlog::ConsoleStream::standard_output }));
    // A failed check inside librats ends the process; leave the reason in the log.
    degitx::set_assert_handler(&dlog::assert_handler);
}

bool openLogFile(const std::string& path)
{
    LogFile& file = logFile();
    const std::lock_guard lock(file.mutex);
    if (!reopen(file, path, file.maxSize, /*rotate=*/true)) {
        return false;
    }
    file.path = path;
    return true;
}

void setLogLevel(LogLevel level)
{
    const char* name = "info";
    switch (level) {
    case LogLevel::Debug:
        name = "debug";
        break;
    case LogLevel::Info:
        name = "info";
        break;
    case LogLevel::Warning:
        name = "warn";
        break;
    case LogLevel::Error:
        name = "error";
        break;
    }
    static_cast<void>(dlog::set_levels(name)); // fails only for a malformed name
}

void writeLog(LogLevel level, std::string_view message)
{
    switch (level) {
    case LogLevel::Debug:
        DEGITX_LOG_DEBUG(kLogApp, "{}", message);
        break;
    case LogLevel::Info:
        DEGITX_LOG_INFO(kLogApp, "{}", message);
        break;
    case LogLevel::Warning:
        DEGITX_LOG_WARN(kLogApp, "{}", message);
        break;
    case LogLevel::Error:
        DEGITX_LOG_ERROR(kLogApp, "{}", message);
        break;
    }
}

void applyLogSizeBudget(int totalMb)
{
    const std::uint64_t maxSize = perFileBytes(std::clamp(totalMb, kMinLogMaxSizeMb, kMaxLogMaxSizeMb));

    LogFile& file = logFile();
    const std::lock_guard lock(file.mutex);
    // Every config write gets here, and nearly none of them changes the budget.
    if (maxSize == file.maxSize) {
        return;
    }
    if (!file.path.empty() && !reopen(file, file.path, maxSize, /*rotate=*/false)) {
        return;
    }
    file.maxSize = maxSize;
}

} // namespace common
} // namespace rats
