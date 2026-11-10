#include "startup_trace.h"

#include "startup_trace_core.h"

#include <cstdio>

namespace Astrea::Explorer::Native::Runtime::StartupTrace {

namespace {

void print(const QString &milestone, const QString &detail, bool firstOnly)
{
    const QByteArray milestoneUtf8 = milestone.toUtf8();
    const double elapsedMs = explorer_startup_trace_elapsed_ms(
        {reinterpret_cast<const uint8_t *>(milestoneUtf8.constData()), size_t(milestoneUtf8.size())},
        firstOnly);
    if (elapsedMs < 0.0)
        return;
    const QByteArray detailUtf8 = detail.toUtf8();
    std::fprintf(stderr, "[startup-trace] %10.2f ms  %-36s %s\n",
                 elapsedMs, milestoneUtf8.constData(), detailUtf8.constData());
    std::fflush(stderr);
}

} // namespace

bool enabled()
{
    static const bool value = qgetenv("ASTREA_EXPLORER_STARTUP_TRACE") == "1";
    return value;
}

void start()
{
    if (enabled())
        explorer_startup_trace_start();
}

void mark(const QString &milestone, const QString &detail)
{
    if (enabled())
        print(milestone, detail, false);
}

void markFirst(const QString &milestone, const QString &detail)
{
    if (enabled())
        print(milestone, detail, true);
}

} // namespace Astrea::Explorer::Native::Runtime::StartupTrace
