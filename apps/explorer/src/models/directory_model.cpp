#include "models/directory_model.h"
#include "thumbnail_work_core.h"
#include <QUrlQuery>

#include <QDateTime>
#include <QScopedValueRollback>
#include <memory>
#include <vector>

#include <utility>

namespace Astrea::Explorer::Native::Backend {

namespace {

ExplorerDirectoryKey directoryKey(const QString &path)
{
    return {reinterpret_cast<const uint16_t *>(path.utf16()), size_t(path.size())};
}
void requireIndex(int32_t status)
{
    if (status != EXPLORER_CORE_OK) qFatal("Explorer directory index failed: %d", status);
}
using Rows = std::unique_ptr<ExplorerDirectoryRows, decltype(&explorer_directory_rows_free)>;
Rows rowPlan(const ExplorerDirectoryIndex *state, int kind, quint64 generation, const QVector<QString> &paths)
{
    std::vector<ExplorerDirectoryKey> keys;
    keys.reserve(size_t(paths.size()));
    for (const auto &path : paths) keys.push_back(directoryKey(path));
    ExplorerDirectoryRows *plan = nullptr;
    requireIndex(explorer_directory_plan(state, kind, generation, keys.data(), keys.size(), &plan));
    return Rows(plan, &explorer_directory_rows_free);
}

QUrl variantUrl(const QVariant &value)
{
    if (value.canConvert<QUrl>()) {
        const QUrl url = value.toUrl();
        if (url.isValid() && !url.isEmpty()) {
            return url;
        }
    }
    return QUrl(value.toString());
}

QDateTime variantDateTime(const QVariant &value)
{
    if (value.canConvert<QDateTime>()) {
        const QDateTime dateTime = value.toDateTime();
        if (dateTime.isValid()) {
            return dateTime;
        }
    }
    bool ok = false;
    const qint64 milliseconds = value.toLongLong(&ok);
    if (ok && milliseconds > 0) {
        return QDateTime::fromMSecsSinceEpoch(milliseconds);
    }
    return QDateTime::fromString(value.toString(), Qt::ISODate);
}

QStringList variantStringList(const QVariant &value)
{
    if (value.canConvert<QStringList>()) {
        return value.toStringList();
    }

    QStringList result;
    for (const QVariant &item : value.toList()) {
        if (item.metaType().id() == QMetaType::QString) {
            result.append(item.toString());
        }
    }
    return result;
}

DirectoryEntry entryFromVariant(const QVariantMap &item)
{
    DirectoryEntry entry;
    entry.fileName = item.value(QStringLiteral("fileName")).toString();
    entry.filePath = item.value(QStringLiteral("filePath")).toString();
    entry.fileUrl = item.contains(QStringLiteral("fileUrl"))
        ? variantUrl(item.value(QStringLiteral("fileUrl")))
        : QUrl::fromLocalFile(entry.filePath);
    entry.fileIsDir = item.value(QStringLiteral("fileIsDir")).toBool();
    entry.fileExecutable = item.value(QStringLiteral("fileExecutable")).toBool();
    entry.fileHidden = item.value(QStringLiteral("fileHidden")).toBool();
    entry.fileSize = item.value(QStringLiteral("fileSize")).toLongLong();
    entry.fileModified = variantDateTime(item.value(QStringLiteral("fileModified")));
    entry.fileKind = item.value(QStringLiteral("fileKind")).toString();
    entry.filePreviewUrl = variantUrl(item.value(QStringLiteral("filePreviewUrl")));
    entry.filePreviewTier = item.value(QStringLiteral("filePreviewTier")).toString();
    entry.fileRemote = item.value(QStringLiteral("fileRemote")).toBool();
    entry.fileMetadataLimited = item.value(QStringLiteral("fileMetadataLimited")).toBool();
    entry.fileFilesystem = item.value(QStringLiteral("fileFilesystem")).toString();
    entry.lastAccessed = item.value(QStringLiteral("lastAccessed")).toLongLong();
    entry.recentSource = item.value(QStringLiteral("recentSource")).toString();
    entry.fileIconName = item.value(QStringLiteral("fileIconName")).toString();
    entry.fileIconNames = variantStringList(item.value(QStringLiteral("fileIconNames")));
    entry.fileIconFileUrl = item.contains(QStringLiteral("fileIconFileUrl"))
        ? variantUrl(item.value(QStringLiteral("fileIconFileUrl")))
        : QUrl();
    entry.fileIconFileVersion = item.value(QStringLiteral("fileIconFileVersion")).toString();
    entry.fileEmblemNames = variantStringList(item.value(QStringLiteral("fileEmblemNames")));
    entry.fileIconMetadataReady = item.value(QStringLiteral("fileIconMetadataReady")).toBool();
    entry.fileIsSymlink = item.value(QStringLiteral("fileIsSymlink")).toBool();
    entry.fileSymlinkBroken = item.value(QStringLiteral("fileSymlinkBroken")).toBool();
    entry.trashItemId = item.value(QStringLiteral("trashItemId")).toString();
    entry.trashInfoPath = item.value(QStringLiteral("trashInfoPath")).toString();
    entry.trashLocationId = item.value(QStringLiteral("trashLocationId")).toString();
    entry.trashOriginalPath = item.value(QStringLiteral("trashOriginalPath")).toString();
    entry.trashDeletionDate = variantDateTime(item.value(QStringLiteral("trashDeletionDate")));
    entry.trashMountTopdir = item.value(QStringLiteral("trashMountTopdir")).toString();
    entry.trashAvailable = item.value(QStringLiteral("trashAvailable")).toBool();
    entry.trashOrphanState = item.value(QStringLiteral("trashOrphanState")).toString();
    return entry;
}

void assignMetadata(
    DirectoryEntry *entry,
    const QVariantMap &item,
    QVector<int> *roles)
{
    const auto assign = [roles](int role) { roles->append(role); };
    if (item.contains(QStringLiteral("fileName"))) {
        const QString value = item.value(QStringLiteral("fileName")).toString();
        if (entry->fileName != value) {
            entry->fileName = value;
            assign(DirectoryModel::FileNameRole);
        }
    }
    if (item.contains(QStringLiteral("fileUrl"))) {
        const QUrl value = variantUrl(item.value(QStringLiteral("fileUrl")));
        if (entry->fileUrl != value) {
            entry->fileUrl = value;
            assign(DirectoryModel::FileUrlRole);
        }
    }
    if (item.contains(QStringLiteral("fileIsDir"))) {
        const bool value = item.value(QStringLiteral("fileIsDir")).toBool();
        if (entry->fileIsDir != value) {
            entry->fileIsDir = value;
            assign(DirectoryModel::FileIsDirRole);
        }
    }
    if (item.contains(QStringLiteral("fileExecutable"))) {
        const bool value = item.value(QStringLiteral("fileExecutable")).toBool();
        if (entry->fileExecutable != value) {
            entry->fileExecutable = value;
            assign(DirectoryModel::FileExecutableRole);
        }
    }
    if (item.contains(QStringLiteral("fileHidden"))) {
        const bool value = item.value(QStringLiteral("fileHidden")).toBool();
        if (entry->fileHidden != value) {
            entry->fileHidden = value;
            assign(DirectoryModel::FileHiddenRole);
        }
    }
    if (item.contains(QStringLiteral("fileSize"))) {
        const qint64 value = item.value(QStringLiteral("fileSize")).toLongLong();
        if (entry->fileSize != value) {
            entry->fileSize = value;
            assign(DirectoryModel::FileSizeRole);
        }
    }
    if (item.contains(QStringLiteral("fileModified"))) {
        const QDateTime value = variantDateTime(item.value(QStringLiteral("fileModified")));
        if (entry->fileModified != value) {
            entry->fileModified = value;
            assign(DirectoryModel::FileModifiedRole);
        }
    }
    if (item.contains(QStringLiteral("fileKind"))) {
        const QString value = item.value(QStringLiteral("fileKind")).toString();
        if (entry->fileKind != value) {
            entry->fileKind = value;
            assign(DirectoryModel::FileKindRole);
        }
    }
    if (item.contains(QStringLiteral("filePreviewUrl"))) {
        const QUrl value = variantUrl(item.value(QStringLiteral("filePreviewUrl")));
        if (entry->filePreviewUrl != value) {
            entry->filePreviewUrl = value;
            assign(DirectoryModel::FilePreviewUrlRole);
        }
    }
    if (item.contains(QStringLiteral("fileRemote"))) {
        const bool value = item.value(QStringLiteral("fileRemote")).toBool();
        if (entry->fileRemote != value) {
            entry->fileRemote = value;
            assign(DirectoryModel::FileRemoteRole);
        }
    }
    if (item.contains(QStringLiteral("fileMetadataLimited"))) {
        const bool value = item.value(QStringLiteral("fileMetadataLimited")).toBool();
        if (entry->fileMetadataLimited != value) {
            entry->fileMetadataLimited = value;
            assign(DirectoryModel::FileMetadataLimitedRole);
        }
    }
    if (item.contains(QStringLiteral("fileFilesystem"))) {
        const QString value = item.value(QStringLiteral("fileFilesystem")).toString();
        if (entry->fileFilesystem != value) {
            entry->fileFilesystem = value;
            assign(DirectoryModel::FileFilesystemRole);
        }
    }
    if (item.contains(QStringLiteral("lastAccessed"))) {
        const qint64 value = item.value(QStringLiteral("lastAccessed")).toLongLong();
        if (entry->lastAccessed != value) {
            entry->lastAccessed = value;
            assign(DirectoryModel::LastAccessedRole);
        }
    }
    if (item.contains(QStringLiteral("recentSource"))) {
        const QString value = item.value(QStringLiteral("recentSource")).toString();
        if (entry->recentSource != value) {
            entry->recentSource = value;
            assign(DirectoryModel::RecentSourceRole);
        }
    }
    if (item.contains(QStringLiteral("fileIconName"))) {
        const QString value = item.value(QStringLiteral("fileIconName")).toString();
        if (entry->fileIconName != value) {
            entry->fileIconName = value;
            assign(DirectoryModel::FileIconNameRole);
        }
    }
    if (item.contains(QStringLiteral("fileIconNames"))) {
        const QStringList value = variantStringList(item.value(QStringLiteral("fileIconNames")));
        if (entry->fileIconNames != value) {
            entry->fileIconNames = value;
            assign(DirectoryModel::FileIconNamesRole);
        }
    }
    if (item.contains(QStringLiteral("fileIconFileUrl"))) {
        const QUrl value = variantUrl(item.value(QStringLiteral("fileIconFileUrl")));
        if (entry->fileIconFileUrl != value) {
            entry->fileIconFileUrl = value;
            assign(DirectoryModel::FileIconFileUrlRole);
        }
    }
    if (item.contains(QStringLiteral("fileIconFileVersion"))) {
        const QString value = item.value(QStringLiteral("fileIconFileVersion")).toString();
        if (entry->fileIconFileVersion != value) {
            entry->fileIconFileVersion = value;
            assign(DirectoryModel::FileIconFileVersionRole);
        }
    }
    if (item.contains(QStringLiteral("fileEmblemNames"))) {
        const QStringList value = variantStringList(item.value(QStringLiteral("fileEmblemNames")));
        if (entry->fileEmblemNames != value) {
            entry->fileEmblemNames = value;
            assign(DirectoryModel::FileEmblemNamesRole);
        }
    }
    if (item.contains(QStringLiteral("fileIconMetadataReady"))) {
        const bool value = item.value(QStringLiteral("fileIconMetadataReady")).toBool();
        if (entry->fileIconMetadataReady != value) {
            entry->fileIconMetadataReady = value;
            assign(DirectoryModel::FileIconMetadataReadyRole);
        }
    }
    if (item.contains(QStringLiteral("fileIsSymlink"))) {
        const bool value = item.value(QStringLiteral("fileIsSymlink")).toBool();
        if (entry->fileIsSymlink != value) {
            entry->fileIsSymlink = value;
            assign(DirectoryModel::FileIsSymlinkRole);
        }
    }
    if (item.contains(QStringLiteral("fileSymlinkBroken"))) {
        const bool value = item.value(QStringLiteral("fileSymlinkBroken")).toBool();
        if (entry->fileSymlinkBroken != value) {
            entry->fileSymlinkBroken = value;
            assign(DirectoryModel::FileSymlinkBrokenRole);
        }
    }
}

} // namespace

DirectoryModel::DirectoryModel(QObject *parent)
    : QAbstractListModel(parent), m_index(explorer_directory_index_new())
{
    if (!m_index) qFatal("Cannot create Explorer directory index");
}
DirectoryModel::~DirectoryModel() { explorer_directory_index_free(m_index); }
int DirectoryModel::indexedRow(const QString &path, quint64 generation, bool checkGeneration) const
{
    intptr_t row = -1;
    requireIndex(explorer_directory_find(m_index, directoryKey(path), generation, checkGeneration, &row));
    if (row >= m_entries.size()) qFatal("Explorer directory index/projection mismatch");
    return int(row);
}

int DirectoryModel::count() const
{
    return m_entries.size();
}

int DirectoryModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return m_entries.size();
}

QVariant DirectoryModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.column() != 0 || index.row() < 0
        || index.row() >= m_entries.size()) {
        return {};
    }

    const DirectoryEntry &entry = m_entries.at(index.row());
    switch (role) {
    case FileNameRole:
        return entry.fileName;
    case FilePathRole:
        return entry.filePath;
    case FileUrlRole:
        return entry.fileUrl;
    case FileIsDirRole:
        return entry.fileIsDir;
    case FileExecutableRole:
        return entry.fileExecutable;
    case FileHiddenRole:
        return entry.fileHidden;
    case FileSizeRole:
        return entry.fileSize;
    case FileModifiedRole:
        return entry.fileModified;
    case FileKindRole:
        return entry.fileKind;
    case FilePreviewUrlRole:
        return entry.filePreviewUrl;
    case FileRemoteRole:
        return entry.fileRemote;
    case FileMetadataLimitedRole:
        return entry.fileMetadataLimited;
    case FileFilesystemRole:
        return entry.fileFilesystem;
    case LastAccessedRole:
        return entry.lastAccessed;
    case RecentSourceRole:
        return entry.recentSource;
    case FileIconNameRole:
        return entry.fileIconName;
    case FileIconNamesRole:
        return entry.fileIconNames;
    case FileIconFileUrlRole:
        return entry.fileIconFileUrl;
    case FileIconFileVersionRole:
        return entry.fileIconFileVersion;
    case FileEmblemNamesRole:
        return entry.fileEmblemNames;
    case FileIconMetadataReadyRole:
        return entry.fileIconMetadataReady;
    case FileIsSymlinkRole:
        return entry.fileIsSymlink;
    case FileSymlinkBrokenRole:
        return entry.fileSymlinkBroken;
    case TrashItemIdRole:
        return entry.trashItemId;
    case TrashInfoPathRole:
        return entry.trashInfoPath;
    case TrashLocationIdRole:
        return entry.trashLocationId;
    case TrashOriginalPathRole:
        return entry.trashOriginalPath;
    case TrashDeletionDateRole:
        return entry.trashDeletionDate;
    case TrashMountTopdirRole:
        return entry.trashMountTopdir;
    case TrashAvailableRole:
        return entry.trashAvailable;
    case TrashOrphanStateRole:
        return entry.trashOrphanState;
    default:
        return {};
    }
}

QHash<int, QByteArray> DirectoryModel::roleNames() const
{
    return {
        {FileNameRole, QByteArrayLiteral("fileName")},
        {FilePathRole, QByteArrayLiteral("filePath")},
        {FileUrlRole, QByteArrayLiteral("fileUrl")},
        {FileIsDirRole, QByteArrayLiteral("fileIsDir")},
        {FileExecutableRole, QByteArrayLiteral("fileExecutable")},
        {FileHiddenRole, QByteArrayLiteral("fileHidden")},
        {FileSizeRole, QByteArrayLiteral("fileSize")},
        {FileModifiedRole, QByteArrayLiteral("fileModified")},
        {FileKindRole, QByteArrayLiteral("fileKind")},
        {FilePreviewUrlRole, QByteArrayLiteral("filePreviewUrl")},
        {FileRemoteRole, QByteArrayLiteral("fileRemote")},
        {FileMetadataLimitedRole, QByteArrayLiteral("fileMetadataLimited")},
        {FileFilesystemRole, QByteArrayLiteral("fileFilesystem")},
        {LastAccessedRole, QByteArrayLiteral("lastAccessed")},
        {RecentSourceRole, QByteArrayLiteral("recentSource")},
        {FileIconNameRole, QByteArrayLiteral("fileIconName")},
        {FileIconNamesRole, QByteArrayLiteral("fileIconNames")},
        {FileIconFileUrlRole, QByteArrayLiteral("fileIconFileUrl")},
        {FileIconFileVersionRole, QByteArrayLiteral("fileIconFileVersion")},
        {FileEmblemNamesRole, QByteArrayLiteral("fileEmblemNames")},
        {FileIconMetadataReadyRole, QByteArrayLiteral("fileIconMetadataReady")},
        {FileIsSymlinkRole, QByteArrayLiteral("fileIsSymlink")},
        {FileSymlinkBrokenRole, QByteArrayLiteral("fileSymlinkBroken")},
        {TrashItemIdRole, QByteArrayLiteral("trashItemId")},
        {TrashInfoPathRole, QByteArrayLiteral("trashInfoPath")},
        {TrashLocationIdRole, QByteArrayLiteral("trashLocationId")},
        {TrashOriginalPathRole, QByteArrayLiteral("trashOriginalPath")},
        {TrashDeletionDateRole, QByteArrayLiteral("trashDeletionDate")},
        {TrashMountTopdirRole, QByteArrayLiteral("trashMountTopdir")},
        {TrashAvailableRole, QByteArrayLiteral("trashAvailable")},
        {TrashOrphanStateRole, QByteArrayLiteral("trashOrphanState")},
    };
}

QVariantMap DirectoryModel::get(int row) const
{
    if (row < 0 || row >= m_entries.size()) {
        return {};
    }

    const QModelIndex modelIndex = index(row, 0);
    const QHash<int, QByteArray> roles = roleNames();
    QVariantMap result;
    for (auto role = roles.cbegin(); role != roles.cend(); ++role) {
        result.insert(
            QString::fromUtf8(role.value()),
            data(modelIndex, role.key()));
    }
    return result;
}

bool DirectoryModel::entryForPath(const QString &filePath, DirectoryEntry *entry) const
{
    if (filePath.isEmpty() || entry == nullptr) {
        return false;
    }

    const int row = indexedRow(filePath, 0, false);
    if (row < 0) return false;
    *entry = m_entries.at(row);
    return true;
}

QVector<DirectoryEntry> DirectoryModel::entries() const
{
    return m_entries;
}

void DirectoryModel::setEntries(QVector<DirectoryEntry> entries, quint64 generation)
{
    applyEntries(std::move(entries), generation);
}

bool DirectoryModel::applyEntries(
    QVector<DirectoryEntry> entries,
    quint64 generation)
{
    if (m_structuralChange || !explorer_directory_accepts_replace(m_index, generation)) return false;
    std::vector<ExplorerDirectoryKey> keys;
    keys.reserve(size_t(entries.size()));
    for (const auto &entry : entries) keys.push_back(directoryKey(entry.filePath));
    ExplorerDirectoryReplacement *raw = nullptr;
    requireIndex(explorer_directory_prepare_replace(m_index, generation, keys.data(), keys.size(), &raw));
    const std::unique_ptr<ExplorerDirectoryReplacement, decltype(&explorer_directory_replacement_free)> plan(
        raw, &explorer_directory_replacement_free);
    if (!plan) return false;
    {
        // Qt structural transactions permit reads in notifications, but no nested
        // mutations. Keep native rows and the Rust index in lockstep at each signal.
        QScopedValueRollback<bool> guard(m_structuralChange, true);
        beginResetModel();
        bool accepted = false;
        requireIndex(explorer_directory_commit_replace(m_index, plan.get(), &accepted));
        if (!accepted) qFatal("Directory replacement superseded inside a guarded Qt reset");
        m_entries = std::move(entries);
        endResetModel();
    }
    emit countChanged();
    return true;
}

bool DirectoryModel::updatePreview(const QString &filePath, const QUrl &previewUrl, quint64 generation)
{
    if (m_structuralChange) return false;
    const int row = indexedRow(filePath, generation, true);
    if (row < 0) return false;
    const auto epoch = explorer_directory_epoch(m_index);
    {
        DirectoryEntry &entry = m_entries[row];
        entry.filePreviewUrl = previewUrl;
        const QString tier = QUrlQuery(previewUrl).queryItemValue(QStringLiteral("cacheTier"));
        const QByteArray encodedTier = tier.toUtf8();
        entry.filePreviewTier = explorer_thumbnail_tier_recognized(
            {reinterpret_cast<const uint8_t *>(encodedTier.constData()), size_t(encodedTier.size())})
            ? tier : QString();
    }
    const QModelIndex changed = index(row, 0);
    emit dataChanged(changed, changed, {FilePreviewUrlRole});
    if (epoch == explorer_directory_epoch(m_index)) emit contentChanged();
    return true;
}

int DirectoryModel::updateMetadata(const QVariantList &items, quint64 generation)
{
    if (m_structuralChange || !explorer_directory_accepts_update(m_index, generation)) return 0;
    QVector<QVariantMap> updates;
    QVector<QString> paths;
    updates.reserve(items.size()); paths.reserve(items.size());
    for (const auto &value : items) {
        updates.append(value.toMap());
        paths.append(updates.last().value(QStringLiteral("filePath")).toString());
    }
    const auto plan = rowPlan(m_index, 0, generation, paths);
    if (!plan) return 0;
    const auto view = explorer_directory_rows_view(plan.get());
    int changedEntries = 0;
    for (size_t item = 0; item < view.len; ++item) {
        if (explorer_directory_epoch(m_index) != view.epoch) break;
        const auto row = view.rows[item];
        if (row < 0) continue;
        QVector<int> roles;
        assignMetadata(&m_entries[int(row)], updates.at(qsizetype(item)), &roles);
        if (!roles.isEmpty()) {
            ++changedEntries;
            emit dataChanged(index(int(row), 0), index(int(row), 0), roles);
        }
    }
    if (changedEntries > 0 && explorer_directory_epoch(m_index) == view.epoch) emit contentChanged();
    return changedEntries;
}

int DirectoryModel::removePaths(const QStringList &paths, quint64 generation)
{
    if (m_structuralChange || paths.isEmpty() || !explorer_directory_accepts_update(m_index, generation)) return 0;
    const auto plan = rowPlan(m_index, 1, generation, paths);
    if (!plan) return 0;
    const auto view = explorer_directory_rows_view(plan.get());
    if (view.len == 0) return 0;
    int removed = 0;
    {
        QScopedValueRollback<bool> guard(m_structuralChange, true);
        for (size_t item = 0; item < view.len; ++item) {
            const int row = int(view.rows[item]);
            beginRemoveRows(QModelIndex(), row, row);
            bool accepted = false;
            requireIndex(explorer_directory_remove_step(m_index, plan.get(), &accepted));
            if (!accepted) qFatal("Directory removal superseded inside a guarded Qt transaction");
            m_entries.removeAt(row);
            endRemoveRows();
            ++removed;
        }
    }
    emit countChanged();
    return removed;
}


QVector<DirectoryEntry> DirectoryModel::entriesFromVariantList(const QVariantList &items)
{
    QVector<DirectoryEntry> entries;
    entries.reserve(items.size());
    for (const QVariant &value : items) {
        const DirectoryEntry entry = entryFromVariant(value.toMap());
        if (!entry.filePath.isEmpty()) {
            entries.append(entry);
        }
    }
    return entries;
}

QVector<QString> DirectoryModel::paths() const
{
    QVector<QString> result;
    result.reserve(m_entries.size());
    for (const DirectoryEntry &entry : m_entries) {
        result.append(entry.filePath);
    }
    return result;
}

quint64 DirectoryModel::generation() const
{
    return explorer_directory_generation(m_index);
}

} // namespace Astrea::Explorer::Native::Backend
