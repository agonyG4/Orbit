#include "services/archive_operation_service.h"

#include <QPointer>

namespace Astrea::Explorer::Native::Services {

ArchiveOperationService::ArchiveOperationService(
    Backend::IRustBackendClient *client,
    QObject *parent)
    : QObject(parent)
    , m_client(client)
{
    Q_ASSERT(m_client != nullptr);
    connect(
        m_client,
        &Backend::IRustBackendClient::archiveOperationProgress,
        this,
        &ArchiveOperationService::handleProgress);
    connect(
        m_client,
        &Backend::IRustBackendClient::archiveOperationReady,
        this,
        &ArchiveOperationService::handleFinished);
    connect(
        m_client,
        &Backend::IRustBackendClient::failed,
        this,
        &ArchiveOperationService::handleFailure);
}

Backend::BackendRequestId ArchiveOperationService::start(
    const Backend::ArchiveOperationRequest &request)
{
    const auto reservation = explorer_tracker_reserve(m_requests.get(), false);
    if (!reservation.epoch)
        return 0;
    const QPointer<ArchiveOperationService> self(this);
    const auto id = m_client->archiveOperation(request);
    if (!self || !explorer_tracker_bind(m_requests.get(), reservation.epoch, id))
        return 0;
    return id;
}

void ArchiveOperationService::cancel(Backend::BackendRequestId requestId)
{
    if (requestId == 0 || requestId != activeRequest()) {
        return;
    }
    m_client->cancel(requestId);
}

Backend::BackendRequestId ArchiveOperationService::activeRequest() const
{
    return explorer_tracker_active(m_requests.get());
}

void ArchiveOperationService::handleProgress(
    Backend::BackendRequestId requestId,
    const Backend::ArchiveOperationProgress &progress)
{
    if (requestId != 0 && requestId == activeRequest()) {
        emit this->progress(requestId, progress);
    }
}

void ArchiveOperationService::handleFinished(
    Backend::BackendRequestId requestId,
    const Backend::ArchiveOperationResult &result)
{
    if (!explorer_tracker_finish(m_requests.get(), requestId))
        return;
    emit finished(requestId, result);
}

void ArchiveOperationService::handleFailure(const Backend::BackendError &error)
{
    if (!explorer_tracker_finish(m_requests.get(), error.requestId))
        return;
    emit failed(error);
}

} // namespace Astrea::Explorer::Native::Services
