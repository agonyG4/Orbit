#include "services/directory_watch_service.h"
#include "directory_watch_core.h"

namespace Astrea::Explorer::Native::Backend {
namespace {
ExplorerDirectoryKey pathKey(const QString &path)
{
    return {path.utf16(), size_t(path.size())};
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
        if (!m_watchedPath.isEmpty()) {
            emit directoryChanged(m_watchedPath);
        }
    });
}

void DirectoryWatchService::watchLocalDirectory(const QString &path)
{
    if (explorer_directory_watch_unchanged(
            pathKey(m_watchedPath), pathKey(path), m_watcher.directories().contains(path))) {
        return;
    }

    clear();
    if (path.isEmpty() || !m_watcher.addPath(path)) {
        return;
    }

    m_watchedPath = path;
    emit watchedPathChanged();
}

void DirectoryWatchService::clear()
{
    m_debounce.stop();
    const QStringList directories = m_watcher.directories();
    if (!directories.isEmpty()) {
        m_watcher.removePaths(directories);
    }

    if (m_watchedPath.isEmpty()) {
        return;
    }

    m_watchedPath.clear();
    emit watchedPathChanged();
}

QString DirectoryWatchService::watchedPath() const
{
    return m_watchedPath;
}

void DirectoryWatchService::handleDirectoryChanged(const QString &path)
{
    const auto delay = explorer_directory_watch_delay(pathKey(m_watchedPath), pathKey(path));
    if (delay > 0)
        m_debounce.start(delay);
}

} // namespace Astrea::Explorer::Native::Backend
