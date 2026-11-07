#include "backend/persistent_worker_transport.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QPointer>

#include <utility>

#include "backend/backend_protocol_bridge.h"
#include "runtime/startup_trace.h"

namespace Astrea::Explorer::Native::Backend {

namespace {

void writeRequest(QProcess *worker, BackendRequestId requestId,
                  const QStringList &arguments = {}, const QByteArray &payload = {},
                  bool cancel = false)
{
    if (worker == nullptr || worker->state() != QProcess::Running)
        return;
    const ProtocolBridge::Strings encoded(arguments);
    const std::unique_ptr<ExplorerBackendBuffer, decltype(&explorer_backend_buffer_free)> buffer(
        explorer_backend_worker_request(requestId, encoded.view(), ProtocolBridge::bytes(payload), cancel),
        &explorer_backend_buffer_free);
    if (!buffer)
        qFatal("Invalid Explorer worker request");
    const auto wire = explorer_backend_buffer_view(buffer.get());
    worker->write(reinterpret_cast<const char *>(wire.data), qint64(wire.len));
}

} // namespace

PersistentWorkerTransport::PersistentWorkerTransport(
    const PersistentWorkerTransportOptions &options,
    QObject *parent)
    : BackendTransport(parent)
    , m_options(options)
    , m_worker(new QProcess(this))
    , m_protocol(explorer_backend_worker_new(), &explorer_backend_worker_free)
{
    m_worker->setProcessChannelMode(QProcess::SeparateChannels);
    connect(m_worker, &QProcess::started, this, [this] {
        Astrea::Explorer::Native::Runtime::StartupTrace::mark(
            QStringLiteral("backend.worker.process_started"), m_worker->program());
        handleWorkerStarted();
    });
    connect(m_worker, &QProcess::readyReadStandardOutput, this, &PersistentWorkerTransport::handleReadyRead);
    connect(m_worker, &QProcess::errorOccurred, this, &PersistentWorkerTransport::handleWorkerError);
    connect(m_worker, &QProcess::finished, this, &PersistentWorkerTransport::handleWorkerFinished);
}

PersistentWorkerTransport::~PersistentWorkerTransport()
{
    failAll(QStringLiteral("worker_shutdown"), QStringLiteral("backend worker shut down"));
    if (m_worker->state() != QProcess::NotRunning) {
        m_worker->terminate();
        if (!m_worker->waitForFinished(250)) {
            m_worker->kill();
            m_worker->waitForFinished(250);
        }
    }
}

BackendRequestId PersistentWorkerTransport::start(const QStringList &arguments)
{
    return start(arguments, {});
}

BackendRequestId PersistentWorkerTransport::start(
    const QStringList &arguments,
    const QByteArray &stdinPayload)
{
    const BackendRequestId requestId = allocateRequestId();
    PendingRequest pending;
    pending.arguments = arguments;
    if (stdinPayload.size() > m_options.maxStdinPayloadBytes) {
        BackendTransportError error;
        error.code = QStringLiteral("input_limit_exceeded");
        error.message = QStringLiteral("backend stdin payload exceeded the configured limit");
        error.requestId = requestId;
        emitFailed(requestId, error);
        return requestId;
    }
    pending.stdinPayload = stdinPayload;
    pending.timeout = new QTimer(this);
    pending.timeout->setSingleShot(true);
    connect(pending.timeout, &QTimer::timeout, this, [this, requestId]() {
        handleTimeout(requestId);
    });
    m_pending.insert(requestId, pending);
    explorer_backend_worker_track(m_protocol.get(), requestId,
                                  ProtocolBridge::bytes(arguments.value(0).toUtf8()));
    if (m_options.requestTimeoutMs > 0) {
        pending.timeout->start(m_options.requestTimeoutMs);
    }

    if (!ensureWorker()) {
        handleWorkerError(QProcess::FailedToStart);
        return requestId;
    }
    m_waitingRequests.append(requestId);
    if (m_worker->state() == QProcess::Running) {
        handleWorkerStarted();
    }
    return requestId;
}

void PersistentWorkerTransport::cancel(BackendRequestId requestId)
{
    auto it = m_pending.find(requestId);
    if (it == m_pending.end()) {
        return;
    }
    BackendTransportError error;
    error.code = QStringLiteral("cancelled");
    error.message = QStringLiteral("request cancelled");
    error.requestId = requestId;
    explorer_backend_worker_forget(m_protocol.get(), requestId);
    const auto pending = m_pending.take(requestId);
    m_waitingRequests.removeAll(requestId);
    if (pending.timeout)
        pending.timeout->deleteLater();
    writeRequest(m_worker, requestId, {}, {}, true);
    emitFailed(requestId, error);
}

QString PersistentWorkerTransport::resolveBackendProgram() const
{
    if (!m_options.backendProgram.isEmpty()) {
        return m_options.backendProgram;
    }
    const QDir applicationDir(QCoreApplication::applicationDirPath());
    const QStringList candidates {
        applicationDir.filePath(QStringLiteral("../libexec/explorer_backend")),
        applicationDir.filePath(QStringLiteral("../libexec/astrea/explorer_backend")),
        applicationDir.filePath(QStringLiteral("explorer_backend")),
    };
    for (const QString &candidate : candidates) {
        if (QFileInfo(candidate).isFile()) {
            return QDir::cleanPath(candidate);
        }
    }
    return QDir::cleanPath(candidates.constLast());
}

bool PersistentWorkerTransport::ensureWorker()
{
    if (m_worker->state() != QProcess::NotRunning) {
        return true;
    }
    m_worker->setProgram(resolveBackendProgram());
    m_worker->setArguments({QStringLiteral("serve")});
    Astrea::Explorer::Native::Runtime::StartupTrace::mark(
        QStringLiteral("backend.worker.spawn"), m_worker->program());
    m_worker->start();
    return true;
}

void PersistentWorkerTransport::handleWorkerStarted()
{
    const QVector<BackendRequestId> waiting = std::exchange(m_waitingRequests, {});
    for (const BackendRequestId requestId : waiting) {
        sendRequest(requestId);
    }
}

void PersistentWorkerTransport::sendRequest(BackendRequestId requestId)
{
    if (m_worker->state() != QProcess::Running || !m_pending.contains(requestId)) {
        return;
    }
    const PendingRequest pending = m_pending.value(requestId);
    writeRequest(m_worker, requestId, pending.arguments, pending.stdinPayload);
}

void PersistentWorkerTransport::handleReadyRead()
{
    explorer_backend_worker_push(m_protocol.get(), ProtocolBridge::bytes(m_worker->readAllStandardOutput()));
    const auto limit = m_options.maxLineBytes > 0 ? size_t(m_options.maxLineBytes) : 0;
    const QPointer<PersistentWorkerTransport> self(this);
    while (self) {
        auto *next = explorer_backend_worker_next(m_protocol.get(), limit);
        if (!next)
            return;
        const std::unique_ptr<ExplorerBackendFrame, decltype(&explorer_backend_frame_free)> frame(
            next, &explorer_backend_frame_free);
        const auto response = explorer_backend_frame_view(frame.get());
        if (response.kind == EXPLORER_BACKEND_LIMIT || response.kind == EXPLORER_BACKEND_PROTOCOL_ERROR) {
            const bool limitExceeded = response.kind == EXPLORER_BACKEND_LIMIT;
            failAll(limitExceeded ? QStringLiteral("output_limit_exceeded") : QStringLiteral("protocol_error"),
                    limitExceeded ? QStringLiteral("worker response exceeded line limit")
                                  : QStringLiteral("invalid persistent worker response"));
            if (self)
                m_worker->kill();
            return;
        }
        const auto id = response.id;
        const auto payload = ProtocolBridge::byteArray(response.payload);
        if (response.kind == EXPLORER_BACKEND_STREAM) {
            emitStreamed(id, payload);
            continue;
        }
        const auto pending = m_pending.take(id);
        if (pending.timeout) {
            pending.timeout->stop();
            pending.timeout->deleteLater();
        }
        if (response.kind == EXPLORER_BACKEND_COMPLETED) {
            emitCompleted(id, payload);
        } else {
            BackendTransportError error;
            error.requestId = id;
            error.code = ProtocolBridge::string(response.code);
            error.message = ProtocolBridge::string(response.error);
            error.stdoutData = payload;
            emitFailed(id, error);
        }
    }
}

void PersistentWorkerTransport::handleWorkerError(QProcess::ProcessError error)
{
    if (error == QProcess::FailedToStart) {
        failAll(QStringLiteral("worker_start_failed"), m_worker->errorString());
    }
}

void PersistentWorkerTransport::handleWorkerFinished(int exitCode, QProcess::ExitStatus status)
{
    Q_UNUSED(exitCode)
    Q_UNUSED(status)
    explorer_backend_worker_reset(m_protocol.get());
    m_waitingRequests.clear();
    if (!m_pending.isEmpty()) {
        failAll(QStringLiteral("worker_crashed"), QStringLiteral("backend worker exited unexpectedly"));
    }
}

void PersistentWorkerTransport::handleTimeout(BackendRequestId requestId)
{
    auto it = m_pending.find(requestId);
    if (it == m_pending.end()) {
        return;
    }
    BackendTransportError error;
    error.code = QStringLiteral("timeout");
    error.message = QStringLiteral("persistent backend request timed out");
    error.requestId = requestId;
    explorer_backend_worker_forget(m_protocol.get(), requestId);
    const auto pending = m_pending.take(requestId);
    m_waitingRequests.removeAll(requestId);
    if (pending.timeout)
        pending.timeout->deleteLater();
    writeRequest(m_worker, requestId, {}, {}, true);
    emitFailed(requestId, error);
}

void PersistentWorkerTransport::failAll(const QString &code, const QString &message)
{
    const auto requests = m_pending.keys();
    const QPointer<PersistentWorkerTransport> self(this);
    for (const BackendRequestId requestId : requests) {
        if (!self)
            return;
        auto it = m_pending.find(requestId);
        if (it == m_pending.end()) {
            continue;
        }
        BackendTransportError error;
        error.code = code;
        error.message = message;
        error.requestId = requestId;
        explorer_backend_worker_forget(m_protocol.get(), requestId);
        const auto pending = m_pending.take(requestId);
        if (pending.timeout)
            pending.timeout->deleteLater();
        m_waitingRequests.removeAll(requestId);
        emitFailed(requestId, error);
    }
}

} // namespace Astrea::Explorer::Native::Backend
