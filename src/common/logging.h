#ifndef RATS_COMMON_LOGGING_H
#define RATS_COMMON_LOGGING_H

#include <string>
#include <string_view>

namespace rats {
namespace common {

// The process-wide log. librats writes to the same one (degitx::log) but installs
// no output of its own, so without these calls neither its records nor ours go
// anywhere. No librats type crosses this header.

enum class LogLevel { Debug, Info, Warning, Error };

// Write records to stdout. Call once, before anything logs.
void installConsoleLog();

// Also write records to the file at `path` (UTF-8, its directory must exist),
// rotating away what an earlier run left there. Replaces a file opened before.
// Returns false, with the reason in the log, when it cannot be opened.
bool openLogFile(const std::string& path);

// Drop records below `level`, ours and those of librats.
void setLogLevel(LogLevel level);

// `message` is UTF-8.
void writeLog(LogLevel level, std::string_view message);

// How much disk the log is allowed to occupy in total, in megabytes: the active
// rats-search.log plus every rotated archive next to it. This is the number the
// user sets ("logs must not eat more than N MB"); the per-file threshold the
// logger actually wants is derived from it in applyLogSizeBudget().
inline constexpr int kDefaultLogMaxSizeMb = 100;
inline constexpr int kMinLogMaxSizeMb = 5;
inline constexpr int kMaxLogMaxSizeMb = 10000;

// Rotated archives kept beside the active file (rats-search.log.1 .. .N), so the
// budget is split across kLogRetentionCount + 1 files. Four archives is a
// compromise: rotation on startup consumes one slot per launch, so fewer slots
// would let a couple of restarts wipe the log of the run that actually crashed,
// while more slots make each file too small to hold a whole session.
inline constexpr int kLogRetentionCount = 4;

// Split totalMb across the active log and its archives and push the result into
// the log file. Called once at startup with the default (config is not
// readable yet) and again from Application::applyConfig() with the stored
// logMaxSizeMb, so changing the setting takes effect without a restart.
// totalMb is clamped to [kMinLogMaxSizeMb, kMaxLogMaxSizeMb].
void applyLogSizeBudget(int totalMb);

} // namespace common
} // namespace rats

#endif // RATS_COMMON_LOGGING_H
