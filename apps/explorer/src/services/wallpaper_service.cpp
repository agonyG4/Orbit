#include "services/wallpaper_service.h"

#include <QStandardPaths>
#include <utility>

#include "launch_policy_core.h"
#include "backend/backend_protocol_bridge.h"

namespace Astrea::Explorer::Native::Services {

WallpaperService::WallpaperService(QObject *parent)
    : QObject(parent)
    , m_requests(explorer_wallpaper_requests_new())
{
}

WallpaperService::~WallpaperService()
{
    for (const auto &active : std::as_const(m_active))
        disconnect(active.process, nullptr, this, nullptr);
    explorer_wallpaper_requests_free(m_requests);
}

quint64 WallpaperService::apply(const QString &path)
{
    const quint64 requestId = explorer_wallpaper_request_begin(m_requests);
    const QString awww = QStandardPaths::findExecutable(QStringLiteral("awww"));
    const QString swww = awww.isEmpty() ? QStandardPaths::findExecutable(QStringLiteral("swww")) : QString();
    const auto provider = explorer_wallpaper_provider(!awww.isEmpty(), !swww.isEmpty());
    const QString &resolved = provider == EXPLORER_WALLPAPER_AWWW ? awww : swww;
    if (provider == EXPLORER_WALLPAPER_NONE) {
        explorer_wallpaper_request_terminal(m_requests, requestId, false, 0, false);
        emit finished(requestId, false, Backend::ProtocolBridge::string(explorer_wallpaper_unavailable_error()));
        return requestId;
    }
    auto *process = new QProcess(this);
    process->setProgram(resolved);
    process->setArguments({Backend::ProtocolBridge::string(explorer_wallpaper_subcommand()), path});
    process->setProcessChannelMode(QProcess::SeparateChannels);
    m_active.insert(requestId, {process});
    connect(process, &QProcess::errorOccurred, this, [this, requestId](QProcess::ProcessError) {
        auto it = m_active.find(requestId);
        if (it == m_active.end()) return;
        auto *const process = it->process;
        const QString error = process->errorString();
        const auto terminal = explorer_wallpaper_request_terminal(
            m_requests, requestId, false, 0, !error.isEmpty());
        if (!terminal.accepted) return;
        process->deleteLater();
        m_active.erase(it);
        emit finished(requestId, terminal.ok, error);
    });
    connect(process, &QProcess::finished, this, [this, requestId](int exitCode, QProcess::ExitStatus status) {
        auto it = m_active.find(requestId);
        if (it == m_active.end()) return;
        auto *const process = it->process;
        const QString error = QString::fromUtf8(process->readAllStandardError()).trimmed();
        const auto terminal = explorer_wallpaper_request_terminal(
            m_requests, requestId, status == QProcess::NormalExit, exitCode, !error.isEmpty());
        if (!terminal.accepted) return;
        const QString resultError = terminal.error_kind == 0 ? QString()
            : terminal.error_kind == 1 ? error
            : Backend::ProtocolBridge::string(explorer_wallpaper_failure_error());
        process->deleteLater();
        m_active.erase(it);
        emit finished(requestId, terminal.ok, resultError);
    });
    process->start();
    return requestId;
}

} // namespace Astrea::Explorer::Native::Services
