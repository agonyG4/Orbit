#include "backend/one_shot_cli_transport.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QPointer>
#include <QTimer>

namespace Astrea::Explorer::Native::Backend {

namespace {

BackendTransportError terminalError(ExplorerBackendTerminalCause cause)
{
    const auto plan = explorer_backend_terminal_error(cause, false);
    BackendTransportError error;
    error.code = ProtocolBridge::string(plan.code);
    error.message = ProtocolBridge::string(plan.message);
    return error;
}

} // namespace

BackendTransport::BackendTransport(QObject *parent)
    : QObject(parent)
{
}

BackendTransport::~BackendTransport() = default;

BackendRequestId BackendTransport::allocateRequestId()
{
    const BackendRequestId requestId = m_nextRequestId;
    ++m_nextRequestId;
    if (m_nextRequestId == 0) {
        m_nextRequestId = 1;
    }
    return requestId;
}

void BackendTransport::emitCompleted(BackendRequestId requestId, const QByteArray &payload)
{
    emit completed(requestId, payload);
}

void BackendTransport::emitStreamed(BackendRequestId requestId, const QByteArray &payload)
{
    emit streamed(requestId, payload);
}

void BackendTransport::emitFailed(
    BackendRequestId requestId,
    const BackendTransportError &error)
{
    emit failed(requestId, error);
}

OneShotCliTransport::OneShotCliTransport(
    const OneShotCliTransportOptions &options,
    QObject *parent)
    : BackendTransport(parent)
    , m_options(options)
    , m_lifecycle(ProtocolBridge::makeLifecycle())
{
}

OneShotCliTransport::~OneShotCliTransport()
{
    const QList<BackendRequestId> activeIds = m_activeRequests.keys();
    for (const BackendRequestId requestId : activeIds) {
        ActiveRequest *request = activeRequest(requestId);
        if (request == nullptr) {
            continue;
        }

        if (request->process != nullptr
            && request->process->state() != QProcess::NotRunning) {
            QProcess *process = request->process;
            process->disconnect(this);
            process->setParent(nullptr);
            QObject::connect(
                process,
                &QProcess::finished,
                process,
                [process](int, QProcess::ExitStatus) { process->deleteLater(); });
            process->terminate();
            process->kill();
            request->process = nullptr;
        }
        releaseRequest(requestId);
    }
}

BackendRequestId OneShotCliTransport::start(const QStringList &arguments)
{
    const BackendRequestId requestId = allocateRequestId();

    ActiveRequest request;
    request.arguments = arguments;
    request.process = new QProcess(this);
    request.timer = new QTimer(this);
    request.terminationTimer = new QTimer(this);
    request.timer->setSingleShot(true);
    request.terminationTimer->setSingleShot(true);

    m_activeRequests.insert(requestId, request);
    explorer_backend_lifecycle_begin(m_lifecycle.get(), requestId);
    ActiveRequest *active = activeRequest(requestId);
    Q_ASSERT(active != nullptr);

    active->process->setProgram(resolveBackendProgram());
    active->process->setArguments(arguments);
    active->process->setProcessChannelMode(QProcess::SeparateChannels);

    connect(
        active->process,
        &QProcess::readyReadStandardOutput,
        this,
        [this, requestId]() { handleStdoutReady(requestId); });
    connect(
        active->process,
        &QProcess::readyReadStandardError,
        this,
        [this, requestId]() { handleStderrReady(requestId); });
    connect(
        active->process,
        &QProcess::errorOccurred,
        this,
        [this, requestId](QProcess::ProcessError) {
            ActiveRequest *current = activeRequest(requestId);
            if (current == nullptr || current->process == nullptr) {
                return;
            }
            handleErrorOccurred(requestId, current->process->errorString());
        });
    connect(
        active->process,
        &QProcess::finished,
        this,
        [this, requestId](int exitCode, QProcess::ExitStatus exitStatus) {
            handleFinished(requestId, exitCode, exitStatus == QProcess::NormalExit);
        });
    connect(
        active->timer,
        &QTimer::timeout,
        this,
        [this, requestId]() { handleTimeout(requestId); });
    connect(
        active->terminationTimer,
        &QTimer::timeout,
        this,
        [this, requestId]() { handleTerminationGraceExpired(requestId); });

    active->process->start();
    active->timer->start(m_options.timeoutMs);

    return requestId;
}

void OneShotCliTransport::cancel(BackendRequestId requestId)
{
    if (activeRequest(requestId) == nullptr) {
        return;
    }

    BackendTransportError error = terminalError(EXPLORER_BACKEND_TERMINAL_CAUSE_CANCELLED);
    error.requestId = requestId;
    completeFailure(requestId, error, EXPLORER_BACKEND_TERMINAL_CAUSE_CANCELLED);
}

QString OneShotCliTransport::resolveBackendProgram() const
{
    if (!m_options.backendProgram.isEmpty()) {
        return m_options.backendProgram;
    }

    const QDir applicationDir(QCoreApplication::applicationDirPath());
    const QStringList candidates = {
        applicationDir.filePath(QStringLiteral("../libexec/explorer_backend")),
        applicationDir.filePath(QStringLiteral("../libexec/astrea/explorer_backend")),
        applicationDir.filePath(QStringLiteral("explorer_backend")),
    };

    for (const QString &candidate : candidates) {
        if (QFileInfo::exists(candidate)) {
            return QDir::cleanPath(candidate);
        }
    }

    return QDir::cleanPath(candidates.constFirst());
}

void OneShotCliTransport::handleStdoutReady(BackendRequestId requestId)
{
    ActiveRequest *request = activeRequest(requestId);
    if (request == nullptr || request->process == nullptr) {
        return;
    }

    const QByteArray chunk = readChunk(
        request->process,
        request->stdoutData.size(),
        m_options.maxStdoutBytes,
        false);
    if (!appendBounded(request->stdoutData, chunk, m_options.maxStdoutBytes)) {
        failOutputLimit(requestId, "stdout");
    }
}

void OneShotCliTransport::handleStderrReady(BackendRequestId requestId)
{
    ActiveRequest *request = activeRequest(requestId);
    if (request == nullptr || request->process == nullptr) {
        return;
    }

    const QByteArray chunk = readChunk(
        request->process,
        request->stderrData.size(),
        m_options.maxStderrBytes,
        true);
    if (!appendBounded(request->stderrData, chunk, m_options.maxStderrBytes)) {
        failOutputLimit(requestId, "stderr");
    }
}

void OneShotCliTransport::handleFinished(
    BackendRequestId requestId,
    int exitCode,
    bool normalExit)
{
    ActiveRequest *request = activeRequest(requestId);
    if (request == nullptr) {
        return;
    }

    if (explorer_backend_lifecycle_is_cancelling(m_lifecycle.get(), requestId)) {
        releaseRequest(requestId);
        return;
    }

    if (request->process != nullptr) {
        const QByteArray stdoutChunk = readChunk(
            request->process,
            request->stdoutData.size(),
            m_options.maxStdoutBytes,
            false);
        if (!appendBounded(request->stdoutData, stdoutChunk, m_options.maxStdoutBytes)) {
            failOutputLimit(requestId, "stdout");
            return;
        }

        const QByteArray stderrChunk = readChunk(
            request->process,
            request->stderrData.size(),
            m_options.maxStderrBytes,
            true);
        if (!appendBounded(request->stderrData, stderrChunk, m_options.maxStderrBytes)) {
            failOutputLimit(requestId, "stderr");
            return;
        }
    }

    const auto outcome = explorer_backend_process_outcome(normalExit, exitCode);
    if (outcome == EXPLORER_BACKEND_PROCESS_CRASHED) {
        BackendTransportError error = terminalError(EXPLORER_BACKEND_TERMINAL_CAUSE_PROCESS_CRASHED);
        error.requestId = requestId;
        error.exitCode = exitCode;
        error.stderrData = request->stderrData;
        completeFailure(requestId, error, EXPLORER_BACKEND_TERMINAL_CAUSE_PROCESS_CRASHED);
        return;
    }

    if (outcome == EXPLORER_BACKEND_PROCESS_NONZERO_EXIT) {
        BackendTransportError error = terminalError(EXPLORER_BACKEND_TERMINAL_CAUSE_PROCESS_EXIT);
        error.message = error.message
                            .arg(exitCode)
                            .arg(QString::fromUtf8(request->stderrData).trimmed());
        error.requestId = requestId;
        error.exitCode = exitCode;
        error.stderrData = request->stderrData;
        completeFailure(requestId, error, EXPLORER_BACKEND_TERMINAL_CAUSE_PROCESS_EXIT);
        return;
    }

    completeSuccess(requestId, request->stdoutData);
}

void OneShotCliTransport::handleErrorOccurred(
    BackendRequestId requestId,
    const QString &message)
{
    ActiveRequest *request = activeRequest(requestId);
    if (request == nullptr) {
        return;
    }

    if (explorer_backend_lifecycle_is_cancelling(m_lifecycle.get(), requestId)) {
        return;
    }

    BackendTransportError error = terminalError(EXPLORER_BACKEND_TERMINAL_CAUSE_PROCESS_ERROR);
    error.message = message;
    error.requestId = requestId;
    error.stderrData = request->stderrData;
    completeFailure(requestId, error, EXPLORER_BACKEND_TERMINAL_CAUSE_PROCESS_ERROR);
}

void OneShotCliTransport::handleTimeout(BackendRequestId requestId)
{
    ActiveRequest *request = activeRequest(requestId);
    if (request == nullptr) {
        return;
    }

    BackendTransportError error = terminalError(EXPLORER_BACKEND_TERMINAL_CAUSE_TIMED_OUT);
    error.message = error.message.arg(m_options.timeoutMs);
    error.requestId = requestId;
    error.stderrData = request->stderrData;
    completeFailure(requestId, error, EXPLORER_BACKEND_TERMINAL_CAUSE_TIMED_OUT);
}

void OneShotCliTransport::handleTerminationGraceExpired(BackendRequestId requestId)
{
    ActiveRequest *request = activeRequest(requestId);
    if (request == nullptr || !explorer_backend_lifecycle_is_cancelling(m_lifecycle.get(), requestId)) {
        return;
    }

    if (request->process == nullptr
        || request->process->state() == QProcess::NotRunning) {
        releaseRequest(requestId);
        return;
    }

    const QPointer<OneShotCliTransport> self(this);
    emit processKillRequested(requestId);
    if (!self)
        return;
    request = activeRequest(requestId);
    if (request != nullptr && request->process != nullptr)
        request->process->kill();
}

QByteArray OneShotCliTransport::readChunk(
    QProcess *process,
    int currentSize,
    int limit,
    bool standardError) const
{
    if (process == nullptr) {
        return {};
    }

    if (limit <= 0) {
        return standardError ? process->readAllStandardError()
                             : process->readAllStandardOutput();
    }

    const qint64 remaining = qMax(0, limit - currentSize);
    const QByteArray available = standardError ? process->readAllStandardError()
                                               : process->readAllStandardOutput();
    return available.left(remaining + 1);
}

bool OneShotCliTransport::appendBounded(
    QByteArray &buffer,
    const QByteArray &chunk,
    int limit) const
{
    if (limit <= 0) {
        buffer.append(chunk);
        return true;
    }

    const qint64 remaining = qMax(0, limit - buffer.size());
    if (chunk.size() > remaining) {
        if (remaining > 0) {
            buffer.append(chunk.constData(), remaining);
        }
        return false;
    }

    buffer.append(chunk);
    return true;
}

void OneShotCliTransport::failOutputLimit(
    BackendRequestId requestId,
    const char *streamName)
{
    ActiveRequest *request = activeRequest(requestId);
    if (request == nullptr) {
        return;
    }

    BackendTransportError error = terminalError(EXPLORER_BACKEND_TERMINAL_CAUSE_OUTPUT_LIMIT);
    error.message = error.message.arg(QString::fromLatin1(streamName));
    error.requestId = requestId;
    if (m_options.maxStderrBytes > 0) {
        error.stderrData = request->stderrData.left(m_options.maxStderrBytes);
    } else {
        error.stderrData = request->stderrData;
    }
    completeFailure(requestId, error, EXPLORER_BACKEND_TERMINAL_CAUSE_OUTPUT_LIMIT);
}

void OneShotCliTransport::completeSuccess(
    BackendRequestId requestId,
    const QByteArray &payload)
{
    ActiveRequest *request = activeRequest(requestId);
    if (request == nullptr || explorer_backend_lifecycle_terminal(
            m_lifecycle.get(), requestId, EXPLORER_BACKEND_TERMINAL_CAUSE_COMPLETED)
            == EXPLORER_BACKEND_TERMINAL_IGNORE) {
        return;
    }

    const QByteArray stablePayload = payload;
    const QPointer<OneShotCliTransport> self(this);
    releaseRequest(requestId);
    if (self)
        emitCompleted(requestId, stablePayload);
}

void OneShotCliTransport::completeFailure(
    BackendRequestId requestId,
    const BackendTransportError &error,
    ExplorerBackendTerminalCause cause)
{
    ActiveRequest *request = activeRequest(requestId);
    if (request == nullptr) {
        return;
    }

    const auto decision = explorer_backend_lifecycle_terminal(m_lifecycle.get(), requestId, cause);
    if (decision == EXPLORER_BACKEND_TERMINAL_IGNORE)
        return;
    const QPointer<OneShotCliTransport> self(this);
    emitFailed(requestId, error);
    if (!self)
        return;
    if (decision == EXPLORER_BACKEND_TERMINAL_PUBLISH_AND_CANCEL)
        performCancellation(requestId);
}

void OneShotCliTransport::performCancellation(BackendRequestId requestId)
{
    ActiveRequest *request = activeRequest(requestId);
    if (request == nullptr) {
        return;
    }

    if (request->timer != nullptr) {
        request->timer->stop();
    }

    if (request->process == nullptr
        || request->process->state() == QProcess::NotRunning) {
        releaseRequest(requestId);
        return;
    }

    const QPointer<OneShotCliTransport> self(this);
    emit processTerminateRequested(requestId);
    if (!self)
        return;
    request = activeRequest(requestId);
    if (request == nullptr || request->process == nullptr)
        return;
    request->process->terminate();
    request = activeRequest(requestId);
    if (request == nullptr)
        return;

    if (request->terminationTimer == nullptr || m_options.terminationGraceMs <= 0) {
        handleTerminationGraceExpired(requestId);
        return;
    }

    request->terminationTimer->start(m_options.terminationGraceMs);
}

void OneShotCliTransport::releaseRequest(BackendRequestId requestId)
{
    ActiveRequest request = m_activeRequests.take(requestId);
    explorer_backend_lifecycle_finish(m_lifecycle.get(), requestId);
    if (request.timer != nullptr) {
        request.timer->stop();
        request.timer->deleteLater();
    }
    if (request.terminationTimer != nullptr) {
        request.terminationTimer->stop();
        request.terminationTimer->deleteLater();
    }
    if (request.process != nullptr) {
        request.process->deleteLater();
    }
    emit requestReleased(requestId);
}

OneShotCliTransport::ActiveRequest *OneShotCliTransport::activeRequest(
    BackendRequestId requestId)
{
    auto it = m_activeRequests.find(requestId);
    if (it == m_activeRequests.end()) {
        return nullptr;
    }
    return &it.value();
}

} // namespace Astrea::Explorer::Native::Backend
