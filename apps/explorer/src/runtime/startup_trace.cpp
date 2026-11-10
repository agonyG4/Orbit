#include "startup_trace.h"

#include "startup_trace_core.h"

namespace Astrea::Explorer::Native::Runtime::StartupTrace {

namespace {

void print(const QString &milestone, const QString &detail, bool firstOnly)
{
    const QByteArray milestoneUtf8 = milestone.toUtf8();
    const QByteArray detailUtf8 = detail.toUtf8();
    explorer_startup_trace_emit(
        {reinterpret_cast<const uint8_t *>(milestoneUtf8.constData()), size_t(milestoneUtf8.size())},
        {reinterpret_cast<const uint8_t *>(detailUtf8.constData()), size_t(detailUtf8.size())},
        firstOnly);
}

} // namespace

bool enabled()
{
    return explorer_startup_trace_enabled();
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
