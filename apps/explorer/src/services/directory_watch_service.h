#pragma once

#include <QFileSystemWatcher>
#include <QTimer>
#include <memory>

#include "directory_watch_core.h"

namespace Astrea::Explorer::Native::Backend {

class DirectoryWatchService final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString watchedPath READ watchedPath NOTIFY watchedPathChanged)

public:
    explicit DirectoryWatchService(QObject *parent = nullptr);

    void watchLocalDirectory(const QString &path);
    void clear();
    QString watchedPath() const;

signals:
    void directoryChanged(const QString &path);
    void watchedPathChanged();

private slots:
    void handleDirectoryChanged(const QString &path);

private:
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
    std::unique_ptr<DirectoryWatch, decltype(&explorer_directory_watch_free)> m_state{
        explorer_directory_watch_new(), &explorer_directory_watch_free};
};

} // namespace Astrea::Explorer::Native::Backend
