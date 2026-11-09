#include "backend/rust_backend_client.h"

#include "backend/backend_protocol_bridge.h"
#include "backend/backend_json_bridge.h"
#include "backend_rows_core.h"
#include "backend_events_core.h"
#include "backend_utility_core.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QTimeZone>

namespace Astrea::Explorer::Native::Backend {

namespace {

template<typename Request>
uint8_t listingFlags(const Request &request)
{
    return (request.showHidden ? EXPLORER_BACKEND_SHOW_HIDDEN : 0)
        | (request.sortAscending ? EXPLORER_BACKEND_SORT_ASCENDING : 0)
        | (request.foldersFirst ? EXPLORER_BACKEND_FOLDERS_FIRST : 0)
        | (request.previews ? EXPLORER_BACKEND_PREVIEWS : 0);
}

using DecodedRows = std::unique_ptr<ExplorerBackendRows, decltype(&explorer_backend_rows_free)>;

DecodedRows rows(const QByteArray &payload, uint8_t kind)
{
    return DecodedRows(explorer_backend_rows_decode(ProtocolBridge::bytes(payload), kind),
                       &explorer_backend_rows_free);
}

template<typename Target>
void assignMetricsCounts(Target &target, ExplorerBackendMetricsCounts counts)
{
    target.bytes = counts.bytes;
    target.fileCount = counts.file_count;
    target.directoryCount = counts.directory_count;
    target.unreadableCount = counts.unreadable_count;
    target.scannedEntryCount = counts.scanned_entry_count;
}

using MetricsDecoded = std::unique_ptr<ExplorerBackendMetrics, decltype(&explorer_backend_metrics_free)>;

MetricsDecoded metrics(const QByteArray &payload, bool streaming)
{
    return MetricsDecoded(explorer_backend_metrics_decode(ProtocolBridge::bytes(payload), streaming),
                          &explorer_backend_metrics_free);
}

DirectoryMetricsProgress metricsProgress(BackendRequestId id, const ExplorerBackendMetrics *decoded,
                                         ExplorerBackendMetricsView view, size_t index)
{
    DirectoryMetricsProgress progress;
    progress.requestId = id;
    progress.operation = ProtocolBridge::string(view.operation);
    progress.state = QStringLiteral("running");
    assignMetricsCounts(progress, explorer_backend_metrics_progress(decoded, index));
    return progress;
}

using DecodedEvents = std::unique_ptr<ExplorerBackendEvents, decltype(&explorer_backend_events_free)>;

DecodedEvents events(const QByteArray &payload, bool archive, bool streaming)
{
    return DecodedEvents(explorer_backend_events_decode(ProtocolBridge::bytes(payload), archive, streaming),
                         &explorer_backend_events_free);
}

FileOperationProgress projectFileProgress(const ExplorerBackendEvents *events, size_t index, BackendRequestId id)
{
    const auto row = explorer_backend_events__file_progress(events, index);
    FileOperationProgress result;
    result.requestId = id;
    result.mode = ProtocolBridge::string(row.mode);
    result.doneCount = row.done_count;
    result.totalCount = row.total_count;
    result.percent = row.percent;
    result.path = ProtocolBridge::string(row.path);
    result.fileName = ProtocolBridge::string(row.file_name);
    result.doneBytes = row.done_bytes;
    result.totalBytes = row.total_bytes;
    return result;
}

ArchiveOperationProgress projectArchiveProgress(const ExplorerBackendEvents *events, size_t index, BackendRequestId id)
{
    const auto row = explorer_backend_events__archive_progress(events, index);
    ArchiveOperationProgress result;
    result.requestId = id;
    result.operation = ProtocolBridge::string(row.operation);
    result.phase = ProtocolBridge::string(row.phase);
    result.doneCount = row.done_count;
    result.totalCount = row.total_count;
    result.bytesDone = row.bytes_done;
    result.bytesTotal = row.bytes_total;
    result.progress = row.progress;
    result.percent = row.percent;
    result.currentPath = ProtocolBridge::string(row.current_path);
    result.currentName = ProtocolBridge::string(row.current_name);
    result.statusText = ProtocolBridge::string(row.status_text);
    return result;
}

FileOperationResult projectFileResult(const ExplorerBackendEvents *events, BackendRequestId id)
{
    const auto row = explorer_backend_events__file_result(events);
    FileOperationResult result;
    result.requestId = id;
    result.ok = row.ok;
    result.mode = ProtocolBridge::string(row.mode);
    result.destination = ProtocolBridge::string(row.destination);
    result.doneCount = row.done_count;
    result.totalCount = row.total_count;
    result.percent = row.percent;
    result.state = ProtocolBridge::string(row.state);
    result.errorCode = ProtocolBridge::string(row.error_code);
    result.errorMessage = ProtocolBridge::string(row.error_message);
    return result;
}

ArchiveOperationResult projectArchiveResult(const ExplorerBackendEvents *events, BackendRequestId id)
{
    const auto row = explorer_backend_events__archive_result(events);
    ArchiveOperationResult result;
    result.requestId = id;
    result.operation = ProtocolBridge::string(row.operation);
    result.state = ProtocolBridge::string(row.state);
    result.errorCode = ProtocolBridge::string(row.error_code);
    result.errorMessage = ProtocolBridge::string(row.error_message);
    result.destination = ProtocolBridge::string(row.destination);
    result.phase = ProtocolBridge::string(row.phase);
    result.doneCount = row.done_count;
    result.totalCount = row.total_count;
    result.bytesDone = row.bytes_done;
    result.bytesTotal = row.bytes_total;
    result.progress = row.progress;
    result.percent = row.percent;
    return result;
}

FileOperationItemResult projectFileItem(const ExplorerBackendEvents *events, size_t index)
{
    const auto row = explorer_backend_events__file_item(events, index);
    FileOperationItemResult result;
    result.source = ProtocolBridge::string(row.source);
    result.target = ProtocolBridge::string(row.target);
    result.status = ProtocolBridge::string(row.status);
    result.errorCode = ProtocolBridge::string(row.error_code);
    result.errorMessage = ProtocolBridge::string(row.error_message);
    return result;
}

ArchiveCapability projectCapability(const ExplorerBackendEvents *events, size_t index)
{
    const auto row = explorer_backend_events__capability(events, index);
    ArchiveCapability result;
    result.id = ProtocolBridge::string(row.id);
    result.label = ProtocolBridge::string(row.label);
    result.extension = ProtocolBridge::string(row.extension);
    result.createSupported = row.create_supported;
    result.extractSupported = row.extract_supported;
    result.createProvider = ProtocolBridge::string(row.create_provider);
    result.extractProvider = ProtocolBridge::string(row.extract_provider);
    result.createPasswordSupported = row.create_password_supported;
    result.extractPasswordSupported = row.extract_password_supported;
    for (size_t i = 0; i < row.profiles; ++i)
        result.profiles.append(ProtocolBridge::string(explorer_backend_events_profile(events, index, i)));
    return result;
}

} // namespace

IRustBackendClient::IRustBackendClient(QObject *parent)
    : QObject(parent)
{
}

IRustBackendClient::~IRustBackendClient() = default;

RustBackendClient::RustBackendClient(BackendTransport *transport, QObject *parent)
    : IRustBackendClient(parent)
    , m_transport(transport)
{
    Q_ASSERT(m_transport != nullptr);

    connect(
        m_transport,
        &BackendTransport::streamed,
        this,
        &RustBackendClient::handleStreamed,
        Qt::QueuedConnection);
    connect(
        m_transport,
        &BackendTransport::completed,
        this,
        [this](BackendRequestId requestId, const QByteArray &payload) {
            const auto pending = explorer_tracker_request(m_pendingRequests.get(), requestId, EXPLORER_REQUEST_TAKE);
            if (!pending.found)
                return;
            const auto kind = static_cast<RequestKind>(pending.kind);

            if (kind == RequestKind::Devices) {
                BackendError error;
                const QVector<DeviceEntry> devices = decodeDevices(requestId, payload, &error);
                if (!error.code.isEmpty()) {
                    emit failed(error);
                } else {
                    emit devicesReady(requestId, devices);
                }
                return;
            }

            if (kind == RequestKind::DeviceOperation) {
                BackendError error;
                const DeviceOperationResult result = decodeDeviceOperation(
                    requestId,
                    payload,
                    &error);
                if (!error.code.isEmpty()) {
                    emit failed(error);
                } else {
                    emit deviceOperationReady(requestId, result);
                }
                return;
            }

            if (kind == RequestKind::FileOperation) {
                BackendError error;
                QVector<FileOperationProgress> progresses;
                const FileOperationResult result = decodeFileOperation(
                    requestId,
                    payload,
                    &error,
                    &progresses);
                if (!error.code.isEmpty()) {
                    emit failed(error);
                } else {
                    const size_t replay = explorer_tracker_replay_start(
                        pending.progress, size_t(progresses.size()));
                    for (size_t index = replay; index < size_t(progresses.size()); ++index) {
                        const FileOperationProgress &progress = progresses.at(qsizetype(index));
                        emit fileOperationProgress(requestId, progress);
                    }
                    emit fileOperationReady(requestId, result);
                }
                return;
            }

            if (kind == RequestKind::ArchiveOperation) {
                BackendError error;
                QVector<ArchiveOperationProgress> progresses;
                const ArchiveOperationResult result = decodeArchiveOperation(
                    requestId,
                    payload,
                    &error,
                    &progresses);
                if (!error.code.isEmpty()) {
                    emit failed(error);
                } else {
                    const size_t replay = explorer_tracker_replay_start(
                        pending.progress, size_t(progresses.size()));
                    for (size_t index = replay; index < size_t(progresses.size()); ++index) {
                        emit archiveOperationProgress(requestId, progresses.at(qsizetype(index)));
                    }
                    emit archiveOperationReady(requestId, result);
                }
                return;
            }

            if (kind == RequestKind::DirectoryMetrics) {
                BackendError error;
                QVector<DirectoryMetricsProgress> progresses;
                const DirectoryMetricsResult result = decodeDirectoryMetrics(
                    requestId,
                    payload,
                    &error,
                    &progresses);
                if (!error.code.isEmpty()) {
                    emit failed(error);
                } else {
                    const size_t replay = explorer_tracker_replay_start(
                        pending.progress, size_t(progresses.size()));
                    for (size_t index = replay; index < size_t(progresses.size()); ++index) {
                        emit directoryMetricsProgress(requestId, progresses.at(qsizetype(index)));
                    }
                    emit directoryMetricsReady(requestId, result);
                }
                return;
            }

            if (kind == RequestKind::Utility) {
                BackendError error;
                const UtilityResult result = decodeUtility(requestId, payload, &error);
                if (!error.code.isEmpty()) {
                    emit failed(error);
                } else {
                    emit utilityReady(requestId, result);
                }
                return;
            }

            BackendError error;
            const QVector<DirectoryEntry> entries =
                decodeEntries(requestId, payload, &error);
            if (!error.code.isEmpty()) {
                emit failed(error);
                return;
            }

            if (kind == RequestKind::List) {
                emit listReady(requestId, entries);
            } else {
                emit searchReady(requestId, entries);
            }
        },
        Qt::QueuedConnection);
    connect(
        m_transport,
        &BackendTransport::failed,
        this,
        [this](
            BackendRequestId requestId,
            const BackendTransportError &transportError) {
            const auto pending = explorer_tracker_request(m_pendingRequests.get(), requestId, EXPLORER_REQUEST_TAKE);
            if (!pending.found)
                return;
            const auto kind = static_cast<RequestKind>(pending.kind);

            if (explorer_tracker_salvage_stdout(
                    pending.kind, !transportError.stdoutData.isEmpty())) {
                if (kind == RequestKind::FileOperation) {
                    BackendError decodeError;
                    QVector<FileOperationProgress> progresses;
                    const FileOperationResult result = decodeFileOperation(
                        requestId, transportError.stdoutData, &decodeError, &progresses);
                    if (decodeError.code.isEmpty()) {
                        const size_t replay = explorer_tracker_replay_start(
                            pending.progress, size_t(progresses.size()));
                        for (size_t index = replay; index < size_t(progresses.size()); ++index)
                            emit fileOperationProgress(requestId, progresses.at(qsizetype(index)));
                        emit fileOperationReady(requestId, result);
                        return;
                    }
                } else if (kind == RequestKind::ArchiveOperation) {
                    BackendError decodeError;
                    QVector<ArchiveOperationProgress> progresses;
                    const ArchiveOperationResult result = decodeArchiveOperation(
                        requestId, transportError.stdoutData, &decodeError, &progresses);
                    if (decodeError.code.isEmpty()) {
                        const size_t replay = explorer_tracker_replay_start(
                            pending.progress, size_t(progresses.size()));
                        for (size_t index = replay; index < size_t(progresses.size()); ++index)
                            emit archiveOperationProgress(requestId, progresses.at(qsizetype(index)));
                        emit archiveOperationReady(requestId, result);
                        return;
                    }
                }
            }

            BackendError error;
            error.code = transportError.code;
            error.message = transportError.message;
            error.requestId = requestId;
            emit failed(error);
        },
        Qt::QueuedConnection);
}

void RustBackendClient::handleStreamed(
    BackendRequestId requestId,
    const QByteArray &payload)
{
    const auto pending = explorer_tracker_request(m_pendingRequests.get(), requestId, EXPLORER_REQUEST_PEEK);
    if (!pending.found)
        return;
    const uint8_t route = explorer_tracker_stream_route(pending.kind);
    if (route == EXPLORER_STREAM_IGNORE)
        return;

    if (route == EXPLORER_STREAM_METRICS) {
        const auto decoded = metrics(payload, true);
        const auto view = explorer_backend_metrics_view(decoded.get());
        if (view.error.len != 0) {
            explorer_tracker_request(m_pendingRequests.get(), requestId, EXPLORER_REQUEST_TAKE);
            emit failed(makeDecodeError(requestId, ProtocolBridge::string(view.error)));
        } else if (view.progress_count != 0) {
            explorer_tracker_request(m_pendingRequests.get(), requestId, EXPLORER_REQUEST_PROGRESS);
            emit directoryMetricsProgress(requestId, metricsProgress(requestId, decoded.get(), view, 0));
        }
        return;
    }

    const bool archive = route == EXPLORER_STREAM_ARCHIVE;
    const auto decoded = events(payload, archive, true);
    const auto view = explorer_backend_events_view(decoded.get());
    if (view.error.len != 0) {
        explorer_tracker_request(m_pendingRequests.get(), requestId, EXPLORER_REQUEST_TAKE);
        emit failed(makeDecodeError(requestId, ProtocolBridge::string(view.error)));
    } else if (view.progress_count != 0) {
        explorer_tracker_request(m_pendingRequests.get(), requestId, EXPLORER_REQUEST_PROGRESS);
        if (archive)
            emit archiveOperationProgress(requestId, projectArchiveProgress(decoded.get(), 0, requestId));
        else
            emit fileOperationProgress(requestId, projectFileProgress(decoded.get(), 0, requestId));
    }
}

BackendRequestId RustBackendClient::list(const ListRequest &request)
{
    const BackendRequestId requestId = m_transport->start(listArguments(request));
    explorer_tracker_insert(m_pendingRequests.get(), requestId, uint8_t(RequestKind::List));
    return requestId;
}

BackendRequestId RustBackendClient::search(const SearchRequest &request)
{
    const BackendRequestId requestId = m_transport->start(searchArguments(request));
    explorer_tracker_insert(m_pendingRequests.get(), requestId, uint8_t(RequestKind::Search));
    return requestId;
}

BackendRequestId RustBackendClient::devices()
{
    const BackendRequestId requestId = m_transport->start(ProtocolBridge::command(EXPLORER_BACKEND_DEVICES));
    explorer_tracker_insert(m_pendingRequests.get(), requestId, uint8_t(RequestKind::Devices));
    return requestId;
}

BackendRequestId RustBackendClient::mount(const QString &devicePath)
{
    const BackendRequestId requestId = m_transport->start(
        ProtocolBridge::command(EXPLORER_BACKEND_MOUNT, {devicePath}));
    explorer_tracker_insert(m_pendingRequests.get(), requestId, uint8_t(RequestKind::DeviceOperation));
    return requestId;
}

BackendRequestId RustBackendClient::unmount(const QString &devicePath)
{
    const BackendRequestId requestId = m_transport->start(
        ProtocolBridge::command(EXPLORER_BACKEND_UNMOUNT, {devicePath}));
    explorer_tracker_insert(m_pendingRequests.get(), requestId, uint8_t(RequestKind::DeviceOperation));
    return requestId;
}

BackendRequestId RustBackendClient::remount(const QString &devicePath)
{
    const BackendRequestId requestId = m_transport->start(
        ProtocolBridge::command(EXPLORER_BACKEND_REMOUNT, {devicePath}));
    explorer_tracker_insert(m_pendingRequests.get(), requestId, uint8_t(RequestKind::DeviceOperation));
    return requestId;
}

BackendRequestId RustBackendClient::fileOperation(const FileOperationRequest &request)
{
    const BackendRequestId requestId = m_transport->start(fileOperationArguments(request));
    explorer_tracker_insert(m_pendingRequests.get(), requestId, uint8_t(RequestKind::FileOperation));
    return requestId;
}

BackendRequestId RustBackendClient::archiveOperation(const ArchiveOperationRequest &request)
{
    const BackendRequestId requestId = m_transport->start(
        archiveOperationArguments(request),
        request.password.toUtf8());
    explorer_tracker_insert(m_pendingRequests.get(), requestId, uint8_t(RequestKind::ArchiveOperation));
    return requestId;
}

BackendRequestId RustBackendClient::directoryMetrics(const DirectoryMetricsRequest &request)
{
    const BackendRequestId requestId = m_transport->start(directoryMetricsArguments(request));
    explorer_tracker_insert(m_pendingRequests.get(), requestId, uint8_t(RequestKind::DirectoryMetrics));
    return requestId;
}

BackendRequestId RustBackendClient::utility(const UtilityRequest &request)
{
    const BackendRequestId requestId = m_transport->start(utilityArguments(request));
    explorer_tracker_insert(m_pendingRequests.get(), requestId, uint8_t(RequestKind::Utility));
    return requestId;
}

void RustBackendClient::cancel(BackendRequestId requestId)
{
    if (!explorer_tracker_request(m_pendingRequests.get(), requestId, EXPLORER_REQUEST_PEEK).found) {
        return;
    }
    m_transport->cancel(requestId);
}

QStringList RustBackendClient::listArguments(const ListRequest &request) const
{
    return ProtocolBridge::command(EXPLORER_BACKEND_LIST, {request.path, request.sortField}, {},
                                   listingFlags(request));
}

QStringList RustBackendClient::searchArguments(const SearchRequest &request) const
{
    return ProtocolBridge::command(EXPLORER_BACKEND_SEARCH,
        {request.rootPath, request.query, request.sortField}, {}, listingFlags(request));
}

QStringList RustBackendClient::fileOperationArguments(const FileOperationRequest &request) const
{
    return ProtocolBridge::command(EXPLORER_BACKEND_FILE_OP,
        {request.mode, request.destination, request.conflictPolicy, request.rename, request.progressMode},
        request.sources);
}

QStringList RustBackendClient::utilityArguments(const UtilityRequest &request) const
{
    return ProtocolBridge::command(EXPLORER_BACKEND_UTILITY, {request.operation}, request.arguments);
}

QStringList RustBackendClient::archiveOperationArguments(const ArchiveOperationRequest &request) const
{
    return ProtocolBridge::command(EXPLORER_BACKEND_ARCHIVE,
        {request.kind, request.archivePath, request.destination, request.destinationMode,
         request.format, request.profile, request.conflictPolicy}, request.sources);
}

QStringList RustBackendClient::directoryMetricsArguments(const DirectoryMetricsRequest &request) const
{
    return ProtocolBridge::command(EXPLORER_BACKEND_METRICS, {}, request.paths);
}

QVector<DirectoryEntry> RustBackendClient::decodeEntries(
    BackendRequestId requestId, const QByteArray &payload, BackendError *error) const
{
    const auto decoded = rows(payload, EXPLORER_BACKEND_LISTING_ROWS);
    const auto message = explorer_backend_rows_error(decoded.get());
    if (message.len != 0) {
        if (error)
            *error = makeDecodeError(requestId, ProtocolBridge::string(message));
        return {};
    }
    QVector<DirectoryEntry> result;
    const auto count = explorer_backend_rows_count(decoded.get());
    result.reserve(qsizetype(count));
    for (size_t i = 0; i < count; ++i) {
        const auto row = explorer_backend__listing_row(decoded.get(), i);
        DirectoryEntry entry;
        entry.fileName = ProtocolBridge::string(row.file_name);
        entry.filePath = ProtocolBridge::string(row.file_path);
        entry.fileUrl = QUrl(ProtocolBridge::string(row.file_url));
        entry.fileIsDir = row.file_is_dir;
        entry.fileExecutable = row.file_executable;
        entry.fileHidden = row.file_hidden;
        entry.fileSize = row.file_size;
        entry.fileModified = QDateTime::fromMSecsSinceEpoch(row.file_modified, QTimeZone::UTC);
        entry.fileKind = ProtocolBridge::string(row.file_kind);
        entry.filePreviewUrl = QUrl(ProtocolBridge::string(row.file_preview_url));
        entry.fileRemote = row.file_remote;
        entry.fileMetadataLimited = row.file_metadata_limited;
        entry.fileFilesystem = ProtocolBridge::string(row.file_filesystem);
        entry.filePreviewTier = ProtocolBridge::string(row.file_preview_tier);
        for (size_t j = 0; j < row.file_icon_names; ++j)
            entry.fileIconNames.append(ProtocolBridge::string(
                explorer_backend_listing_name(decoded.get(), i, false, j)));
        const auto icon = QUrl(ProtocolBridge::string(row.file_icon_file_url));
        if (icon.isValid())
            entry.fileIconFileUrl = icon;
        entry.fileIconFileVersion = ProtocolBridge::string(row.file_icon_file_version);
        for (size_t j = 0; j < row.file_emblem_names; ++j)
            entry.fileEmblemNames.append(ProtocolBridge::string(
                explorer_backend_listing_name(decoded.get(), i, true, j)));
        entry.fileIconMetadataReady = row.file_icon_metadata_ready;
        entry.fileIsSymlink = row.file_is_symlink;
        entry.fileSymlinkBroken = row.file_symlink_broken;
        entry.trashItemId = ProtocolBridge::string(row.trash_item_id);
        entry.trashInfoPath = ProtocolBridge::string(row.trash_info_path);
        entry.trashLocationId = ProtocolBridge::string(row.trash_location_id);
        entry.trashOriginalPath = ProtocolBridge::string(row.trash_original_path);
        entry.trashDeletionDate = QDateTime::fromString(ProtocolBridge::string(row.trash_deletion_date), Qt::ISODate);
        entry.trashMountTopdir = ProtocolBridge::string(row.trash_mount_topdir);
        entry.trashAvailable = row.trash_available;
        entry.trashOrphanState = ProtocolBridge::string(row.trash_orphan_state);
        result.append(std::move(entry));
    }
    return result;
}

QVector<DeviceEntry> RustBackendClient::decodeDevices(
    BackendRequestId requestId, const QByteArray &payload, BackendError *error) const
{
    const auto decoded = rows(payload, EXPLORER_BACKEND_DEVICE_ROWS);
    const auto message = explorer_backend_rows_error(decoded.get());
    if (message.len != 0) {
        if (error)
            *error = makeDecodeError(requestId, ProtocolBridge::string(message));
        return {};
    }
    QVector<DeviceEntry> result;
    const auto count = explorer_backend_rows_count(decoded.get());
    result.reserve(qsizetype(count));
    for (size_t i = 0; i < count; ++i) {
        const auto row = explorer_backend__device_row(decoded.get(), i);
        DeviceEntry entry;
        entry.id = ProtocolBridge::string(row.id);
        entry.devicePath = ProtocolBridge::string(row.device_path);
        entry.title = ProtocolBridge::string(row.title);
        entry.subtitle = ProtocolBridge::string(row.subtitle);
        entry.mountPath = ProtocolBridge::string(row.mount_path);
        entry.desiredMountPath = ProtocolBridge::string(row.desired_mount_path);
        entry.mounted = row.mounted;
        entry.canMount = row.can_mount;
        entry.canUnmount = row.can_unmount;
        entry.canRemount = row.can_remount;
        entry.removable = row.removable;
        entry.icon = ProtocolBridge::string(row.icon);
        result.append(std::move(entry));
    }
    return result;
}

DeviceOperationResult RustBackendClient::decodeDeviceOperation(
    BackendRequestId requestId, const QByteArray &payload, BackendError *error) const
{
    const auto decoded = rows(payload, EXPLORER_BACKEND_DEVICE_OPERATION);
    const auto message = explorer_backend_rows_error(decoded.get());
    if (message.len != 0) {
        if (error)
            *error = makeDecodeError(requestId, ProtocolBridge::string(message));
        return {};
    }
    const auto row = explorer_backend__device_operation_row(decoded.get(), 0);
    DeviceOperationResult entry;
    entry.ok = row.ok;
    entry.mountPath = ProtocolBridge::string(row.mount_path);
    entry.message = ProtocolBridge::string(row.message);
    return entry;
}

FileOperationResult RustBackendClient::decodeFileOperation(
    BackendRequestId requestId, const QByteArray &payload, BackendError *error,
    QVector<FileOperationProgress> *progresses) const
{
    const auto decoded = events(payload, false, false);
    const auto view = explorer_backend_events_view(decoded.get());
    if (view.error.len != 0) {
        if (error)
            *error = makeDecodeError(requestId, ProtocolBridge::string(view.error));
        return {};
    }
    if (progresses) {
        progresses->reserve(qsizetype(view.progress_count));
        for (size_t i = 0; i < view.progress_count; ++i)
            progresses->append(projectFileProgress(decoded.get(), i, requestId));
    }
    auto result = projectFileResult(decoded.get(), requestId);
    result.items.reserve(qsizetype(view.item_count));
    for (size_t i = 0; i < view.item_count; ++i)
        result.items.append(projectFileItem(decoded.get(), i));
    return result;
}

ArchiveOperationResult RustBackendClient::decodeArchiveOperation(
    BackendRequestId requestId, const QByteArray &payload, BackendError *error,
    QVector<ArchiveOperationProgress> *progresses) const
{
    const auto decoded = events(payload, true, false);
    const auto view = explorer_backend_events_view(decoded.get());
    if (view.error.len != 0) {
        if (error)
            *error = makeDecodeError(requestId, ProtocolBridge::string(view.error));
        return {};
    }
    if (progresses) {
        progresses->reserve(qsizetype(view.progress_count));
        for (size_t i = 0; i < view.progress_count; ++i)
            progresses->append(projectArchiveProgress(decoded.get(), i, requestId));
    }
    auto result = projectArchiveResult(decoded.get(), requestId);
    result.capabilities.reserve(qsizetype(view.capability_count));
    for (size_t i = 0; i < view.capability_count; ++i)
        result.capabilities.append(projectCapability(decoded.get(), i));
    return result;
}

DirectoryMetricsResult RustBackendClient::decodeDirectoryMetrics(
    BackendRequestId requestId,
    const QByteArray &payload,
    BackendError *error,
    QVector<DirectoryMetricsProgress> *progresses) const
{
    const auto decoded = metrics(payload, false);
    const auto view = explorer_backend_metrics_view(decoded.get());
    if (view.error.len != 0) {
        if (error)
            *error = makeDecodeError(requestId, ProtocolBridge::string(view.error));
        return {};
    }
    if (progresses) {
        progresses->reserve(qsizetype(view.progress_count));
        for (size_t i = 0; i < view.progress_count; ++i)
            progresses->append(metricsProgress(requestId, decoded.get(), view, i));
    }
    DirectoryMetricsResult result;
    result.requestId = requestId;
    result.operation = ProtocolBridge::string(view.operation);
    result.state = ProtocolBridge::string(view.state);
    result.errorCode = ProtocolBridge::string(view.error_code);
    result.errorMessage = ProtocolBridge::string(view.error_message);
    assignMetricsCounts(result, view.counts);
    return result;
}

UtilityResult RustBackendClient::decodeUtility(
    BackendRequestId requestId,
    const QByteArray &payload,
    BackendError *error) const
{
    const std::unique_ptr<ExplorerBackendUtility, decltype(&explorer_backend_utility_free)> decoded(
        explorer_backend_utility_decode(ProtocolBridge::bytes(payload)), &explorer_backend_utility_free);
    const auto message = explorer_backend_utility_error(decoded.get());
    if (message.len != 0) {
        if (error)
            *error = makeDecodeError(requestId, ProtocolBridge::string(message));
        return {};
    }
    const auto root = explorer_backend_utility_node(decoded.get(), 0);
    const auto object = ProtocolBridge::projectJson(decoded.get(), 0, root).toObject();
    UtilityResult result;
    result.requestId = requestId;
    result.operation = object.value(QStringLiteral("operation")).toString();
    result.ok = object.value(QStringLiteral("ok")).toBool();
    result.data = object;
    result.errorCode = object.value(QStringLiteral("errorCode")).toString();
    result.errorMessage = object.value(QStringLiteral("error")).toString();
    return result;
}

BackendError RustBackendClient::makeDecodeError(
    BackendRequestId requestId,
    const QString &message) const
{
    BackendError error;
    error.code = QStringLiteral("decode_error");
    error.message = message;
    error.requestId = requestId;
    return error;
}

} // namespace Astrea::Explorer::Native::Backend
