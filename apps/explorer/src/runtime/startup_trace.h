#pragma once

#include <QString>

namespace Astrea::Explorer::Native::Runtime::StartupTrace {

// Opt-in startup timeline: set ASTREA_EXPLORER_STARTUP_TRACE=1 to print one stderr line per milestone.
bool enabled();

// Starts the clock every milestone is measured from. Call first thing in the process.
void start();

// Prints "[startup-trace] <ms since start> <milestone> <detail>" when enabled. Thread-safe.
void mark(const QString &milestone, const QString &detail = {});

// Like mark, but only the first call for a given milestone prints. Thread-safe.
void markFirst(const QString &milestone, const QString &detail = {});

} // namespace Astrea::Explorer::Native::Runtime::StartupTrace
