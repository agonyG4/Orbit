#include "services/wallpaper_service.h"

#include <QStandardPaths>

#include "launch_policy_core.h"
#include "backend/backend_protocol_bridge.h"

namespace Astrea::Explorer::Native::Services {

WallpaperService::WallpaperService(QObject *parent)
    : QObject(parent)
{
}

quint64 WallpaperService::apply(const QString &path)
{
    const quint64 requestId = m_nextRequest++;
    const QString awww = QStandardPaths::findExecutable(QStringLiteral("awww"));
    const QString swww = awww.isEmpty() ? QStandardPaths::findExecutable(QStringLiteral("swww")) : QString();
    const auto provider = explorer_wallpaper_provider(!awww.isEmpty(), !swww.isEmpty());
    const QString &resolved = provider == EXPLORER_WALLPAPER_AWWW ? awww : swww;
    if (provider == EXPLORER_WALLPAPER_NONE) {
        emit finished(requestId, false, QStringLiteral("no supported wallpaper command is installed"));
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
        const QString error = it->process->errorString();
        it->process->deleteLater();
        m_active.erase(it);
        emit finished(requestId, false, error);
    });
    connect(process, &QProcess::finished, this, [this, requestId](int exitCode, QProcess::ExitStatus status) {
        auto it = m_active.find(requestId);
        if (it == m_active.end()) return;
        const QString error = QString::fromUtf8(it->process->readAllStandardError()).trimmed();
        const bool ok = explorer_wallpaper_exit(status == QProcess::NormalExit, exitCode);
        it->process->deleteLater();
        m_active.erase(it);
        emit finished(requestId, ok, ok ? QString() : (error.isEmpty() ? QStringLiteral("wallpaper command failed") : error));
    });
    process->start();
    return requestId;
}

} // namespace Astrea::Explorer::Native::Services
