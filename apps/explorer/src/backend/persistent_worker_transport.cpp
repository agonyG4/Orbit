#include "backend/persistent_worker_transport.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <utility>

#include "runtime/startup_trace.h"

namespace Astrea::Explorer::Native::Backend {

namespace {

void writeCancellation(QProcess *worker, BackendRequestId requestId)
{
    if (worker == nullptr || worker->state() != QProcess::Running) {
        return;
    }
    const QJsonObject request {
        {QStringLiteral("version"), 1},
        {QStringLiteral("id"), QStringLiteral("cancel-%1").arg(requestId)},
        {QStringLiteral("arguments"), QJsonArray {
            QStringLiteral("cancel"),
            QString::number(requestId),
        }},
    };
    worker->write(QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n');
}

} // namespace

PersistentWorkerTransport::PersistentWorkerTransport(
    const PersistentWorkerTransportOptions &options,
    QObject *parent)
    : BackendTransport(parent)
    , m_options(options)
    , m_worker(new QProcess(this))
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
    pending.retainOnlyLastStreamedPayload =
        arguments.value(0) == QStringLiteral("directory-metrics");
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
    writeCancellation(m_worker, requestId);
    emitFailed(requestId, error);
    m_waitingRequests.removeAll(requestId);
    if (it->timeout != nullptr) {
        it->timeout->deleteLater();
    }
    m_pending.erase(it);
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
    QJsonArray encodedArguments;
    for (const QString &argument : pending.arguments) {
        encodedArguments.append(argument);
    }
    QJsonObject request {
        {QStringLiteral("version"), 1},
        {QStringLiteral("id"), QString::number(requestId)},
        {QStringLiteral("arguments"), encodedArguments},
    };
    if (!pending.stdinPayload.isEmpty()) {
        request.insert(
            QStringLiteral("stdinPayload"),
            QString::fromUtf8(pending.stdinPayload));
    }
    m_worker->write(QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n');
}

void PersistentWorkerTransport::handleReadyRead()
{
    m_readBuffer.append(m_worker->readAllStandardOutput());

    while (true) {
        const qsizetype newline = m_readBuffer.indexOf('\n');
        if (newline < 0) {
            if (m_options.maxLineBytes > 0 && m_readBuffer.size() > m_options.maxLineBytes) {
                failAll(QStringLiteral("output_limit_exceeded"), QStringLiteral("worker response exceeded line limit"));
                m_worker->kill();
            }
            return;
        }
        if (m_options.maxLineBytes > 0 && newline > m_options.maxLineBytes) {
            failAll(QStringLiteral("output_limit_exceeded"), QStringLiteral("worker response exceeded line limit"));
            m_worker->kill();
            return;
        }
        const QByteArray line = m_readBuffer.left(newline).trimmed();
        m_readBuffer.remove(0, newline + 1);
        if (line.isEmpty()) {
            continue;
        }
        QJsonParseError parseError;
        const QJsonDocument document = QJsonDocument::fromJson(line, &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
            failAll(QStringLiteral("protocol_error"), QStringLiteral("invalid persistent worker response"));
            m_worker->kill();
            return;
        }
        const QJsonObject response = document.object();
        bool okId = false;
        const BackendRequestId requestId = response.value(QStringLiteral("id")).toString().toULongLong(&okId);
        if (!okId || !m_pending.contains(requestId)) {
            continue;
        }
        if (response.value(QStringLiteral("stream")).toBool(false)) {
            const QByteArray payload = response.value(QStringLiteral("payload")).toString().toUtf8();
            auto pending = m_pending.find(requestId);
            if (pending->retainOnlyLastStreamedPayload) {
                pending->streamedPayload = payload;
            } else {
                pending->streamedPayload.append(payload);
            }
            emitStreamed(requestId, payload);
            continue;
        }
        PendingRequest pending = m_pending.take(requestId);
        if (pending.timeout != nullptr) {
            pending.timeout->stop();
            pending.timeout->deleteLater();
        }
        if (response.value(QStringLiteral("ok")).toBool(false)) {
            const QByteArray payload = response.value(QStringLiteral("payload")).toString().toUtf8();
            if (pending.retainOnlyLastStreamedPayload) {
                emitCompleted(requestId, payload);
                continue;
            } else {
                pending.streamedPayload.append(payload);
            }
            emitCompleted(requestId, pending.streamedPayload);
        } else {
            BackendTransportError error;
            error.code = response.value(QStringLiteral("errorCode")).toString(QStringLiteral("worker_error"));
            error.message = response.value(QStringLiteral("error")).toString(QStringLiteral("backend worker request failed"));
            error.requestId = requestId;
            error.stdoutData = pending.streamedPayload;
            error.stdoutData.append(response.value(QStringLiteral("payload")).toString().toUtf8());
            emitFailed(requestId, error);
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
    if (!m_pending.isEmpty()) {
        failAll(QStringLiteral("worker_crashed"), QStringLiteral("backend worker exited unexpectedly"));
    }
    m_readBuffer.clear();
    m_waitingRequests.clear();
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
    writeCancellation(m_worker, requestId);
    emitFailed(requestId, error);
    m_waitingRequests.removeAll(requestId);
    it->timeout->deleteLater();
    m_pending.erase(it);
}

void PersistentWorkerTransport::failAll(const QString &code, const QString &message)
{
    const auto requests = m_pending.keys();
    for (const BackendRequestId requestId : requests) {
        auto it = m_pending.find(requestId);
        if (it == m_pending.end()) {
            continue;
        }
        BackendTransportError error;
        error.code = code;
        error.message = message;
        error.requestId = requestId;
        emitFailed(requestId, error);
        if (it->timeout != nullptr) {
            it->timeout->deleteLater();
        }
        m_waitingRequests.removeAll(requestId);
        m_pending.erase(it);
    }
}

} // namespace Astrea::Explorer::Native::Backend
