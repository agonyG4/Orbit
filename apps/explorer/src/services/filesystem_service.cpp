#include "services/filesystem_service.h"

#include "backend/backend_protocol_bridge.h"
#include "filesystem_requests_core.h"

namespace Astrea::Explorer::Native::Services {

using namespace Astrea::Explorer::Native::Backend;

FilesystemService::FilesystemService(IRustBackendClient *client, QObject *parent)
    : QObject(parent)
    , m_client(client)
{
    Q_ASSERT(m_client != nullptr);
    qRegisterMetaType<UtilityResult>();
    connect(
        m_client,
        &IRustBackendClient::utilityReady,
        this,
        [this](BackendRequestId requestId, const UtilityResult &result) {
            if (!explorer_tracker_request(m_pending.get(), requestId, EXPLORER_REQUEST_TAKE).found)
                return;
            emit operationFinished(result);
        },
        Qt::QueuedConnection);
    connect(
        m_client,
        &IRustBackendClient::failed,
        this,
        [this](const BackendError &error) {
            const auto pending = explorer_tracker_request(m_pending.get(), error.requestId, EXPLORER_REQUEST_TAKE);
            if (!pending.found)
                return;
            UtilityResult result;
            result.requestId = error.requestId;
            result.operation = ProtocolBridge::string(explorer_filesystem_operation(pending.kind));
            result.errorCode = error.code;
            result.errorMessage = error.message;
            emit operationFinished(result);
        },
        Qt::QueuedConnection);
}

BackendRequestId FilesystemService::createFolder(
    const QString &basePath,
    const QString &name)
{
    return request(EXPLORER_FS_CREATE, {basePath, name});
}

BackendRequestId FilesystemService::renamePath(
    const QString &sourcePath,
    const QString &newName)
{
    return request(EXPLORER_FS_RENAME, {sourcePath, newName});
}

BackendRequestId FilesystemService::suggestDirectories(
    const QString &basePath,
    const QString &prefix)
{
    return request(EXPLORER_FS_SUGGEST, {basePath, prefix});
}

BackendRequestId FilesystemService::checkExecutable(const QString &program)
{
    return request(EXPLORER_FS_WHICH, {program});
}

BackendRequestId FilesystemService::properties(const QString &path)
{
    return request(EXPLORER_FS_PROPERTIES, {path});
}

BackendRequestId FilesystemService::createDesktopShortcut(const QString &path)
{
    return request(EXPLORER_FS_SHORTCUT, {path});
}

BackendRequestId FilesystemService::networkMountProbe(const QString &rootPath)
{
    return request(EXPLORER_FS_NETWORK_PROBE, {rootPath});
}

BackendRequestId FilesystemService::installAppImage(const QString &path)
{
    return request(EXPLORER_FS_APPIMAGE, {path});
}

BackendRequestId FilesystemService::networkMount(const QString &address)
{
    return request(EXPLORER_FS_NETWORK_MOUNT, {address});
}

BackendRequestId FilesystemService::trash(
    const QString &trashFiles,
    const QString &trashInfo,
    const QStringList &paths)
{
    return request(EXPLORER_FS_TRASH, {trashFiles, trashInfo}, paths);
}

BackendRequestId FilesystemService::restoreTrash(
    const QString &trashInfo,
    const QString &fallbackDirectory,
    const QStringList &paths)
{
    return request(EXPLORER_FS_RESTORE, {trashInfo, fallbackDirectory}, paths);
}

BackendRequestId FilesystemService::emptyTrash(
    const QString &trashFiles,
    const QString &trashInfo)
{
    return request(EXPLORER_FS_EMPTY, {trashFiles, trashInfo});
}

BackendRequestId FilesystemService::deletePermanently(
    const QStringList &paths,
    const QStringList &metadataPaths)
{
    return request(EXPLORER_FS_DELETE, {}, paths, metadataPaths);
}

BackendRequestId FilesystemService::request(
    uint8_t kind, const QStringList &fixed, const QStringList &paths, const QStringList &metadata)
{
    const ProtocolBridge::Strings encodedFixed(fixed);
    const ProtocolBridge::Strings encodedPaths(paths);
    const ProtocolBridge::Strings encodedMetadata(metadata);
    const std::unique_ptr<ExplorerBackendArguments, decltype(&explorer_backend_arguments_free)> args(
        explorer_filesystem_arguments(kind, encodedFixed.view(), encodedPaths.view(), encodedMetadata.view()),
        &explorer_backend_arguments_free);
    if (!args)
        return 0;
    UtilityRequest request;
    request.operation = ProtocolBridge::string(explorer_filesystem_operation(kind));
    const auto count = explorer_backend_arguments_count(args.get());
    request.arguments.reserve(qsizetype(count));
    for (size_t i = 0; i < count; ++i)
        request.arguments.append(ProtocolBridge::string(explorer_backend_argument(args.get(), i)));
    const auto requestId = m_client->utility(request);
    explorer_tracker_insert(m_pending.get(), requestId, kind);
    return requestId;
}

} // namespace Astrea::Explorer::Native::Services
