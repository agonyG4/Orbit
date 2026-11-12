#include "models/directory_model.h"
#include "thumbnail_work_core.h"
#include <QUrlQuery>

#include <QDateTime>
#include <array>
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
class StructuralChangeGuard final
{
  public:
    explicit StructuralChangeGuard(ExplorerDirectoryIndex *index) : m_index(index)
    {
        if (!explorer_directory_begin_structural_change(m_index))
            qFatal("Nested Explorer directory structural transaction");
    }
    ~StructuralChangeGuard() { explorer_directory_end_structural_change(m_index); }
    StructuralChangeGuard(const StructuralChangeGuard &) = delete;
    StructuralChangeGuard &operator=(const StructuralChangeGuard &) = delete;

  private:
    ExplorerDirectoryIndex *m_index;
};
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

QVector<ExplorerDirectoryEntryField> entryFieldPlan(const QVariantMap &item, const QString &filePath,
                                                    bool *include)
{
    const QStringList names = item.keys();
    QVector<QByteArray> encodedKeys;
    QVector<ExplorerCoreString> keys;
    encodedKeys.reserve(names.size());
    keys.reserve(names.size());
    for (const QString &name : names) {
        encodedKeys.append(name.toUtf8());
        const QByteArray &encoded = encodedKeys.constLast();
        keys.append({reinterpret_cast<const uint8_t *>(encoded.constData()), size_t(encoded.size())});
    }
    std::array<ExplorerDirectoryEntryField, EXPLORER_DIRECTORY_ENTRY_FIELD_COUNT> output{};
    size_t outputLength = 0;
    requireIndex(explorer_directory_entry_field_plan(
        keys.constData(), size_t(keys.size()), directoryKey(filePath), include, output.data(), output.size(),
        &outputLength));
    QVector<ExplorerDirectoryEntryField> result;
    result.reserve(qsizetype(outputLength));
    for (size_t index = 0; index < outputLength; ++index)
        result.append(output[index]);
    return result;
}

DirectoryEntry entryFromVariant(const QVariantMap &item, bool *include)
{
    DirectoryEntry entry;
    const QString path = item.value(QStringLiteral("filePath")).toString();
    const auto plan = entryFieldPlan(item, path, include);
    bool fileUrlPresent = false;
    for (const ExplorerDirectoryEntryField &selected : plan) {
        switch (selected.field) {
        case EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_NAME:
            entry.fileName = item.value(QStringLiteral("fileName")).toString(); break;
        case EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_PATH:
            entry.filePath = path; break;
        case EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_URL:
            fileUrlPresent = true;
            entry.fileUrl = variantUrl(item.value(QStringLiteral("fileUrl"))); break;
        case EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_IS_DIR:
            entry.fileIsDir = item.value(QStringLiteral("fileIsDir")).toBool(); break;
        case EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_EXECUTABLE:
            entry.fileExecutable = item.value(QStringLiteral("fileExecutable")).toBool(); break;
        case EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_HIDDEN:
            entry.fileHidden = item.value(QStringLiteral("fileHidden")).toBool(); break;
        case EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_SIZE:
            entry.fileSize = item.value(QStringLiteral("fileSize")).toLongLong(); break;
        case EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_MODIFIED:
            entry.fileModified = variantDateTime(item.value(QStringLiteral("fileModified"))); break;
        case EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_KIND:
            entry.fileKind = item.value(QStringLiteral("fileKind")).toString(); break;
        case EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_PREVIEW_URL:
            entry.filePreviewUrl = variantUrl(item.value(QStringLiteral("filePreviewUrl"))); break;
        case EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_PREVIEW_TIER:
            entry.filePreviewTier = item.value(QStringLiteral("filePreviewTier")).toString(); break;
        case EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_REMOTE:
            entry.fileRemote = item.value(QStringLiteral("fileRemote")).toBool(); break;
        case EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_METADATA_LIMITED:
            entry.fileMetadataLimited = item.value(QStringLiteral("fileMetadataLimited")).toBool(); break;
        case EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_FILESYSTEM:
            entry.fileFilesystem = item.value(QStringLiteral("fileFilesystem")).toString(); break;
        case EXPLORER_DIRECTORY_ENTRY_FIELD_LAST_ACCESSED:
            entry.lastAccessed = item.value(QStringLiteral("lastAccessed")).toLongLong(); break;
        case EXPLORER_DIRECTORY_ENTRY_FIELD_RECENT_SOURCE:
            entry.recentSource = item.value(QStringLiteral("recentSource")).toString(); break;
        case EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_ICON_NAME:
            entry.fileIconName = item.value(QStringLiteral("fileIconName")).toString(); break;
        case EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_ICON_NAMES:
            entry.fileIconNames = variantStringList(item.value(QStringLiteral("fileIconNames"))); break;
        case EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_ICON_FILE_URL:
            entry.fileIconFileUrl = variantUrl(item.value(QStringLiteral("fileIconFileUrl"))); break;
        case EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_ICON_FILE_VERSION:
            entry.fileIconFileVersion = item.value(QStringLiteral("fileIconFileVersion")).toString(); break;
        case EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_EMBLEM_NAMES:
            entry.fileEmblemNames = variantStringList(item.value(QStringLiteral("fileEmblemNames"))); break;
        case EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_ICON_METADATA_READY:
            entry.fileIconMetadataReady = item.value(QStringLiteral("fileIconMetadataReady")).toBool(); break;
        case EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_IS_SYMLINK:
            entry.fileIsSymlink = item.value(QStringLiteral("fileIsSymlink")).toBool(); break;
        case EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_SYMLINK_BROKEN:
            entry.fileSymlinkBroken = item.value(QStringLiteral("fileSymlinkBroken")).toBool(); break;
        case EXPLORER_DIRECTORY_ENTRY_FIELD_TRASH_ITEM_ID:
            entry.trashItemId = item.value(QStringLiteral("trashItemId")).toString(); break;
        case EXPLORER_DIRECTORY_ENTRY_FIELD_TRASH_INFO_PATH:
            entry.trashInfoPath = item.value(QStringLiteral("trashInfoPath")).toString(); break;
        case EXPLORER_DIRECTORY_ENTRY_FIELD_TRASH_LOCATION_ID:
            entry.trashLocationId = item.value(QStringLiteral("trashLocationId")).toString(); break;
        case EXPLORER_DIRECTORY_ENTRY_FIELD_TRASH_ORIGINAL_PATH:
            entry.trashOriginalPath = item.value(QStringLiteral("trashOriginalPath")).toString(); break;
        case EXPLORER_DIRECTORY_ENTRY_FIELD_TRASH_DELETION_DATE:
            entry.trashDeletionDate = variantDateTime(item.value(QStringLiteral("trashDeletionDate"))); break;
        case EXPLORER_DIRECTORY_ENTRY_FIELD_TRASH_MOUNT_TOPDIR:
            entry.trashMountTopdir = item.value(QStringLiteral("trashMountTopdir")).toString(); break;
        case EXPLORER_DIRECTORY_ENTRY_FIELD_TRASH_AVAILABLE:
            entry.trashAvailable = item.value(QStringLiteral("trashAvailable")).toBool(); break;
        case EXPLORER_DIRECTORY_ENTRY_FIELD_TRASH_ORPHAN_STATE:
            entry.trashOrphanState = item.value(QStringLiteral("trashOrphanState")).toString(); break;
        default:
            qFatal("Unexpected Explorer directory entry field: %d", selected.field);
        }
    }
    if (!fileUrlPresent)
        entry.fileUrl = QUrl::fromLocalFile(entry.filePath);
    return entry;
}

QVector<ExplorerDirectoryMetadataFieldPatch> metadataPatchPlan(const QVariantMap &item)
{
    const QStringList names = item.keys();
    QVector<QByteArray> encodedKeys;
    QVector<ExplorerCoreString> keys;
    encodedKeys.reserve(names.size());
    keys.reserve(names.size());
    for (const QString &name : names)
    {
        encodedKeys.append(name.toUtf8());
        const QByteArray &encoded = encodedKeys.constLast();
        keys.append({reinterpret_cast<const uint8_t *>(encoded.constData()), size_t(encoded.size())});
    }

    std::array<ExplorerDirectoryMetadataFieldPatch, EXPLORER_DIRECTORY_METADATA_FIELD_COUNT> output{};
    size_t outputLength = 0;
    requireIndex(explorer_directory_metadata_patch_plan(keys.constData(), size_t(keys.size()), output.data(),
                                                        output.size(), &outputLength));
    QVector<ExplorerDirectoryMetadataFieldPatch> plan;
    plan.reserve(qsizetype(outputLength));
    for (size_t index = 0; index < outputLength; ++index)
        plan.append(output[index]);
    return plan;
}

template <typename T> void assignIfChanged(T *target, T value, int role, QVector<int> *roles)
{
    if (*target == value) return;
    *target = std::move(value);
    roles->append(role);
}

void assignMetadata(DirectoryEntry *entry, const QVariantMap &item, QVector<int> *roles)
{
    for (const ExplorerDirectoryMetadataFieldPatch &field : metadataPatchPlan(item))
    {
        switch (field.field)
        {
        case EXPLORER_DIRECTORY_FIELD_FILE_NAME:
            assignIfChanged(&entry->fileName, item.value(QStringLiteral("fileName")).toString(), field.role,
                            roles);
            break;
        case EXPLORER_DIRECTORY_FIELD_FILE_URL:
            assignIfChanged(&entry->fileUrl, variantUrl(item.value(QStringLiteral("fileUrl"))), field.role,
                            roles);
            break;
        case EXPLORER_DIRECTORY_FIELD_FILE_IS_DIR:
            assignIfChanged(&entry->fileIsDir, item.value(QStringLiteral("fileIsDir")).toBool(), field.role,
                            roles);
            break;
        case EXPLORER_DIRECTORY_FIELD_FILE_EXECUTABLE:
            assignIfChanged(&entry->fileExecutable, item.value(QStringLiteral("fileExecutable")).toBool(),
                            field.role, roles);
            break;
        case EXPLORER_DIRECTORY_FIELD_FILE_HIDDEN:
            assignIfChanged(&entry->fileHidden, item.value(QStringLiteral("fileHidden")).toBool(), field.role,
                            roles);
            break;
        case EXPLORER_DIRECTORY_FIELD_FILE_SIZE:
            assignIfChanged(&entry->fileSize, item.value(QStringLiteral("fileSize")).toLongLong(), field.role,
                            roles);
            break;
        case EXPLORER_DIRECTORY_FIELD_FILE_MODIFIED:
            assignIfChanged(&entry->fileModified, variantDateTime(item.value(QStringLiteral("fileModified"))),
                            field.role, roles);
            break;
        case EXPLORER_DIRECTORY_FIELD_FILE_KIND:
            assignIfChanged(&entry->fileKind, item.value(QStringLiteral("fileKind")).toString(), field.role,
                            roles);
            break;
        case EXPLORER_DIRECTORY_FIELD_FILE_PREVIEW_URL:
            assignIfChanged(&entry->filePreviewUrl, variantUrl(item.value(QStringLiteral("filePreviewUrl"))),
                            field.role, roles);
            break;
        case EXPLORER_DIRECTORY_FIELD_FILE_REMOTE:
            assignIfChanged(&entry->fileRemote, item.value(QStringLiteral("fileRemote")).toBool(), field.role,
                            roles);
            break;
        case EXPLORER_DIRECTORY_FIELD_FILE_METADATA_LIMITED:
            assignIfChanged(&entry->fileMetadataLimited,
                            item.value(QStringLiteral("fileMetadataLimited")).toBool(), field.role, roles);
            break;
        case EXPLORER_DIRECTORY_FIELD_FILE_FILESYSTEM:
            assignIfChanged(&entry->fileFilesystem, item.value(QStringLiteral("fileFilesystem")).toString(),
                            field.role, roles);
            break;
        case EXPLORER_DIRECTORY_FIELD_LAST_ACCESSED:
            assignIfChanged(&entry->lastAccessed, item.value(QStringLiteral("lastAccessed")).toLongLong(),
                            field.role, roles);
            break;
        case EXPLORER_DIRECTORY_FIELD_RECENT_SOURCE:
            assignIfChanged(&entry->recentSource, item.value(QStringLiteral("recentSource")).toString(),
                            field.role, roles);
            break;
        case EXPLORER_DIRECTORY_FIELD_FILE_ICON_NAME:
            assignIfChanged(&entry->fileIconName, item.value(QStringLiteral("fileIconName")).toString(),
                            field.role, roles);
            break;
        case EXPLORER_DIRECTORY_FIELD_FILE_ICON_NAMES:
            assignIfChanged(&entry->fileIconNames,
                            variantStringList(item.value(QStringLiteral("fileIconNames"))), field.role,
                            roles);
            break;
        case EXPLORER_DIRECTORY_FIELD_FILE_ICON_FILE_URL:
            assignIfChanged(&entry->fileIconFileUrl,
                            variantUrl(item.value(QStringLiteral("fileIconFileUrl"))), field.role, roles);
            break;
        case EXPLORER_DIRECTORY_FIELD_FILE_ICON_FILE_VERSION:
            assignIfChanged(&entry->fileIconFileVersion,
                            item.value(QStringLiteral("fileIconFileVersion")).toString(), field.role, roles);
            break;
        case EXPLORER_DIRECTORY_FIELD_FILE_EMBLEM_NAMES:
            assignIfChanged(&entry->fileEmblemNames,
                            variantStringList(item.value(QStringLiteral("fileEmblemNames"))), field.role,
                            roles);
            break;
        case EXPLORER_DIRECTORY_FIELD_FILE_ICON_METADATA_READY:
            assignIfChanged(&entry->fileIconMetadataReady,
                            item.value(QStringLiteral("fileIconMetadataReady")).toBool(), field.role, roles);
            break;
        case EXPLORER_DIRECTORY_FIELD_FILE_IS_SYMLINK:
            assignIfChanged(&entry->fileIsSymlink, item.value(QStringLiteral("fileIsSymlink")).toBool(),
                            field.role, roles);
            break;
        case EXPLORER_DIRECTORY_FIELD_FILE_SYMLINK_BROKEN:
            assignIfChanged(&entry->fileSymlinkBroken,
                            item.value(QStringLiteral("fileSymlinkBroken")).toBool(), field.role, roles);
            break;
        default:
            qFatal("Explorer metadata planner returned an unknown field: %d", field.field);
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
    return static_cast<int>(explorer_directory_count(m_index));
}

int DirectoryModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return count();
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
    if (!explorer_directory_accepts_replace(m_index, generation)) return false;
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
        StructuralChangeGuard guard(m_index);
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
    if (explorer_directory_is_structural_change(m_index)) return false;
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
    if (!explorer_directory_accepts_update(m_index, generation)) return 0;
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
    if (paths.isEmpty() || !explorer_directory_accepts_update(m_index, generation)) return 0;
    const auto plan = rowPlan(m_index, 1, generation, paths);
    if (!plan) return 0;
    const auto view = explorer_directory_rows_view(plan.get());
    if (view.len == 0) return 0;
    int removed = 0;
    {
        StructuralChangeGuard guard(m_index);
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
        bool include = false;
        const DirectoryEntry entry = entryFromVariant(value.toMap(), &include);
        if (include) {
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
