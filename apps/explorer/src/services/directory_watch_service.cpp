#include "services/directory_watch_service.h"
#include "directory_watch_core.h"
#include <cstring>

namespace Astrea::Explorer::Native::Backend {
namespace {
ExplorerDirectoryKey pathKey(const QString &path)
{
    return {path.utf16(), size_t(path.size())};
}
QString qtString(ExplorerDirectoryKey value)
{
    if (value.len == 0) return {};
    QString result(qsizetype(value.len), Qt::Uninitialized);
    std::memcpy(result.data(), value.data, value.len * sizeof(uint16_t));
    return result;
}
} // namespace

DirectoryWatchService::DirectoryWatchService(QObject *parent)
    : QObject(parent)
{
    m_debounce.setSingleShot(true);

    connect(
        &m_watcher,
        &QFileSystemWatcher::directoryChanged,
        this,
        &DirectoryWatchService::handleDirectoryChanged);
    connect(&m_debounce, &QTimer::timeout, this, [this]() {
        const auto path = watchedPath();
        if (!path.isEmpty()) {
            emit directoryChanged(path);
        }
    });
}

void DirectoryWatchService::watchLocalDirectory(const QString &path)
{
    if (explorer_directory_watch_state_unchanged(
            m_state.get(), pathKey(path), m_watcher.directories().contains(path))) {
        return;
    }

    clear();
    if (path.isEmpty() || !m_watcher.addPath(path)) {
        return;
    }

    if (!explorer_directory_watch_set(m_state.get(), pathKey(path)))
        qFatal("Cannot update Explorer directory watch state");
    emit watchedPathChanged();
}

void DirectoryWatchService::clear()
{
    m_debounce.stop();
    const QStringList directories = m_watcher.directories();
    if (!directories.isEmpty()) {
        m_watcher.removePaths(directories);
    }

    if (!explorer_directory_watch_clear(m_state.get())) {
        return;
    }

    emit watchedPathChanged();
}

QString DirectoryWatchService::watchedPath() const
{
    return qtString(explorer_directory_watch_path(m_state.get()));
}

void DirectoryWatchService::handleDirectoryChanged(const QString &path)
{
    const auto delay = explorer_directory_watch_state_delay(m_state.get(), pathKey(path));
    if (delay > 0)
        m_debounce.start(delay);
}

} // namespace Astrea::Explorer::Native::Backend
