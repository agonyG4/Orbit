#pragma once

#include <QAbstractListModel>
#include <QHash>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

#include "backend/backend_types.h"
#include "directory_index_core.h"

namespace Astrea::Explorer::Native::Backend {

class DirectoryModel final : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)

  public:
    enum Role
    {
        FileNameRole = EXPLORER_DIRECTORY_ROLE_FILE_NAME,
        FilePathRole = FileNameRole + 1,
        FileUrlRole = EXPLORER_DIRECTORY_ROLE_FILE_URL,
        FileIsDirRole = EXPLORER_DIRECTORY_ROLE_FILE_IS_DIR,
        FileExecutableRole = EXPLORER_DIRECTORY_ROLE_FILE_EXECUTABLE,
        FileHiddenRole = EXPLORER_DIRECTORY_ROLE_FILE_HIDDEN,
        FileSizeRole = EXPLORER_DIRECTORY_ROLE_FILE_SIZE,
        FileModifiedRole = EXPLORER_DIRECTORY_ROLE_FILE_MODIFIED,
        FileKindRole = EXPLORER_DIRECTORY_ROLE_FILE_KIND,
        FilePreviewUrlRole = EXPLORER_DIRECTORY_ROLE_FILE_PREVIEW_URL,
        FileRemoteRole = EXPLORER_DIRECTORY_ROLE_FILE_REMOTE,
        FileMetadataLimitedRole = EXPLORER_DIRECTORY_ROLE_FILE_METADATA_LIMITED,
        FileFilesystemRole = EXPLORER_DIRECTORY_ROLE_FILE_FILESYSTEM,
        LastAccessedRole = EXPLORER_DIRECTORY_ROLE_LAST_ACCESSED,
        RecentSourceRole = EXPLORER_DIRECTORY_ROLE_RECENT_SOURCE,
        FileIconNameRole = EXPLORER_DIRECTORY_ROLE_FILE_ICON_NAME,
        FileIconNamesRole = EXPLORER_DIRECTORY_ROLE_FILE_ICON_NAMES,
        FileIconFileUrlRole = EXPLORER_DIRECTORY_ROLE_FILE_ICON_FILE_URL,
        FileIconFileVersionRole = EXPLORER_DIRECTORY_ROLE_FILE_ICON_FILE_VERSION,
        FileEmblemNamesRole = EXPLORER_DIRECTORY_ROLE_FILE_EMBLEM_NAMES,
        FileIconMetadataReadyRole = EXPLORER_DIRECTORY_ROLE_FILE_ICON_METADATA_READY,
        FileIsSymlinkRole = EXPLORER_DIRECTORY_ROLE_FILE_IS_SYMLINK,
        FileSymlinkBrokenRole = EXPLORER_DIRECTORY_ROLE_FILE_SYMLINK_BROKEN,
        TrashItemIdRole = FileSymlinkBrokenRole + 1,
        TrashInfoPathRole,
        TrashLocationIdRole,
        TrashOriginalPathRole,
        TrashDeletionDateRole,
        TrashMountTopdirRole,
        TrashAvailableRole,
        TrashOrphanStateRole,
    };
    Q_ENUM(Role)

    explicit DirectoryModel(QObject *parent = nullptr);
    ~DirectoryModel() override;

    int count() const;
    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    Q_INVOKABLE QVariantMap get(int row) const;
    bool entryForPath(const QString &filePath, DirectoryEntry *entry) const;

    void setEntries(QVector<DirectoryEntry> entries, quint64 generation);
    bool applyEntries(QVector<DirectoryEntry> entries, quint64 generation);
    bool updatePreview(const QString &filePath, const QUrl &previewUrl, quint64 generation);
    int updateMetadata(const QVariantList &items, quint64 generation);
    int removePaths(const QStringList &paths, quint64 generation);
    static QVector<DirectoryEntry> entriesFromVariantList(const QVariantList &items);
    QVector<QString> paths() const;
    QVector<DirectoryEntry> entries() const;

    quint64 generation() const;

  signals:
    void countChanged();
    void contentChanged();

  private:
    QVector<DirectoryEntry> m_entries;
    int indexedRow(const QString &path, quint64 generation, bool checkGeneration) const;
    ExplorerDirectoryIndex *m_index = nullptr;
    bool m_structuralChange = false;
};

} // namespace Astrea::Explorer::Native::Backend
