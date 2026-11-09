#include "services/directory_metrics_service.h"

#include "backend_metrics_core.h"

#include <QByteArray>
#include <QPointer>

namespace Astrea::Explorer::Native::Services {

DirectoryMetricsService::DirectoryMetricsService(
    Backend::IRustBackendClient *client,
    QObject *parent)
    : QObject(parent)
    , m_client(client)
{
    Q_ASSERT(m_client != nullptr);
    qRegisterMetaType<Backend::DirectoryMetricsProgress>();
    qRegisterMetaType<Backend::DirectoryMetricsResult>();
    connect(
        m_client,
        &Backend::IRustBackendClient::directoryMetricsProgress,
        this,
        &DirectoryMetricsService::handleProgress);
    connect(
        m_client,
        &Backend::IRustBackendClient::directoryMetricsReady,
        this,
        &DirectoryMetricsService::handleFinished);
    connect(
        m_client,
        &Backend::IRustBackendClient::failed,
        this,
        &DirectoryMetricsService::handleFailure);
}

Backend::BackendRequestId DirectoryMetricsService::start(const QStringList &paths)
{
    if (paths.isEmpty()) {
        return 0;
    }
    const auto reservation = explorer_tracker_reserve(m_requests.get(), true);
    const QPointer<DirectoryMetricsService> self(this);
    if (reservation.superseded != 0) {
        emit superseded(reservation.superseded);
        if (!self)
            return 0;
        m_client->cancel(reservation.superseded);
    }
    if (!self || !explorer_tracker_reserved(m_requests.get(), reservation.epoch))
        return 0;
    Backend::DirectoryMetricsRequest request;
    request.paths = paths;
    const auto id = m_client->directoryMetrics(request);
    if (!self)
        return 0;
    if (!explorer_tracker_bind(m_requests.get(), reservation.epoch, id)) {
        if (id != 0)
            m_client->cancel(id);
        return 0;
    }
    return id;
}

void DirectoryMetricsService::cancel(Backend::BackendRequestId requestId)
{
    if (!explorer_tracker_matches_active(m_requests.get(), requestId)) {
        return;
    }
    m_client->cancel(requestId);
}

Backend::BackendRequestId DirectoryMetricsService::activeRequest() const
{
    return explorer_tracker_active(m_requests.get());
}

void DirectoryMetricsService::handleProgress(
    Backend::BackendRequestId requestId,
    const Backend::DirectoryMetricsProgress &progress)
{
    if (explorer_tracker_matches_active(m_requests.get(), requestId)) {
        emit this->progress(requestId, progress);
    }
}

void DirectoryMetricsService::handleFinished(
    Backend::BackendRequestId requestId,
    const Backend::DirectoryMetricsResult &result)
{
    if (!explorer_tracker_finish(m_requests.get(), requestId))
        return;
    emit finished(requestId, result);
}

void DirectoryMetricsService::handleFailure(const Backend::BackendError &error)
{
    if (!explorer_tracker_finish(m_requests.get(), error.requestId))
        return;
    const QByteArray errorCode = error.code.toUtf8();
    if (explorer_backend_metrics_failure_is_cancelled(
            {reinterpret_cast<const uint8_t *>(errorCode.constData()), size_t(errorCode.size())})) {
        Backend::DirectoryMetricsResult result;
        result.requestId = error.requestId;
        result.operation = QStringLiteral("directory-metrics");
        result.state = QStringLiteral("cancelled");
        result.errorCode = error.code;
        result.errorMessage = error.message;
        emit finished(error.requestId, result);
        return;
    }
    emit failed(error);
}

} // namespace Astrea::Explorer::Native::Services
