#include "services/file_operation_service.h"

namespace Astrea::Explorer::Native::Services {

FileOperationService::FileOperationService(
    Backend::IRustBackendClient *client,
    QObject *parent)
    : QObject(parent)
    , m_client(client)
{
    Q_ASSERT(m_client != nullptr);
    connect(
        m_client,
        &Backend::IRustBackendClient::fileOperationProgress,
        this,
        &FileOperationService::handleProgress);
    connect(
        m_client,
        &Backend::IRustBackendClient::fileOperationReady,
        this,
        &FileOperationService::handleFinished);
    connect(
        m_client,
        &Backend::IRustBackendClient::failed,
        this,
        &FileOperationService::handleFailure);
}

Backend::BackendRequestId FileOperationService::start(
    const Backend::FileOperationRequest &request)
{
    const Backend::BackendRequestId requestId = m_client->fileOperation(request);
    explorer_tracker_insert(m_requests.get(), requestId, 0);
    return requestId;
}

void FileOperationService::cancel(Backend::BackendRequestId requestId)
{
    if (!explorer_tracker_request(m_requests.get(), requestId, EXPLORER_REQUEST_PEEK).found) {
        return;
    }
    m_client->cancel(requestId);
}

void FileOperationService::handleProgress(
    Backend::BackendRequestId requestId,
    const Backend::FileOperationProgress &progress)
{
    if (explorer_tracker_request(m_requests.get(), requestId, EXPLORER_REQUEST_PEEK).found) {
        emit this->progress(requestId, progress);
    }
}

void FileOperationService::handleFinished(
    Backend::BackendRequestId requestId,
    const Backend::FileOperationResult &result)
{
    if (!explorer_tracker_request(m_requests.get(), requestId, EXPLORER_REQUEST_TAKE).found) {
        return;
    }
    emit finished(requestId, result);
}

void FileOperationService::handleFailure(const Backend::BackendError &error)
{
    if (!explorer_tracker_request(m_requests.get(), error.requestId, EXPLORER_REQUEST_TAKE).found) {
        return;
    }
    emit failed(error);
}

} // namespace Astrea::Explorer::Native::Services
