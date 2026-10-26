#include "startup_trace.h"

#include <QElapsedTimer>
#include <QMutex>
#include <QMutexLocker>
#include <QSet>

#include <cstdio>

namespace Astrea::Explorer::Native::Runtime::StartupTrace {

namespace {

QElapsedTimer &clock()
{
    static QElapsedTimer timer;
    return timer;
}

struct FirstMarks {
    QMutex mutex;
    QSet<QByteArray> seen;
};

FirstMarks &firstMarks()
{
    static FirstMarks marks;
    return marks;
}

void print(const QString &milestone, const QString &detail)
{
    const double elapsedMs = double(clock().nsecsElapsed()) / 1000000.0;
    const QByteArray milestoneUtf8 = milestone.toUtf8();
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
    if (enabled()) {
        clock().start();
    }
}

void mark(const QString &milestone, const QString &detail)
{
    if (enabled()) {
        print(milestone, detail);
    }
}

void markFirst(const QString &milestone, const QString &detail)
{
    if (!enabled()) {
        return;
    }
    FirstMarks &marks = firstMarks();
    {
        QMutexLocker lock(&marks.mutex);
        const QByteArray key = milestone.toUtf8();
        if (marks.seen.contains(key)) {
            return;
        }
        marks.seen.insert(key);
    }
    print(milestone, detail);
}

} // namespace Astrea::Explorer::Native::Runtime::StartupTrace
