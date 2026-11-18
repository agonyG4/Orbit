#include "services/launch_service.h"

#include "backend/backend_protocol_bridge.h"
#include "launch_policy_core.h"

#include <utility>

#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>

namespace Astrea::Explorer::Native::Services {

namespace {

LaunchSpec makeLaunch(const QString &program, uint8_t kind, const QString &path,
                      const QStringList &files = {}, const QStringList &urls = {})
{
    namespace Bridge = Backend::ProtocolBridge;
    const Bridge::Strings encodedFiles(files);
    const Bridge::Strings encodedUrls(urls);
    const std::unique_ptr<ExplorerBackendArguments, decltype(&explorer_backend_arguments_free)> arguments(
        explorer_launch_arguments(kind, Bridge::bytes(path.toUtf8()), encodedFiles.view(),
                                  encodedUrls.view()), &explorer_backend_arguments_free);
    if (!arguments)
        return {};
    QStringList args;
    const auto count = explorer_backend_arguments_count(arguments.get());
    args.reserve(qsizetype(count));
    for (size_t i = 0; i < count; ++i)
        args.append(Bridge::string(explorer_backend_argument(arguments.get(), i)));
    return {program, args};
}

QByteArray runLauncher(const QString &program, const QStringList &arguments, QString *error)
{
    QProcess process;
    process.setProgram(program);
    process.setArguments(arguments);
    process.start();
    if (!process.waitForFinished(5000)) {
        process.kill();
        process.waitForFinished(500);
        if (error)
            *error = QStringLiteral("launcher_timeout");
        return {};
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        if (error) {
            const QString message = QString::fromUtf8(process.readAllStandardError()).trimmed();
            *error = message.isEmpty() ? QStringLiteral("launcher_failed") : message;
        }
        return {};
    }
    return process.readAllStandardOutput();
}

} // namespace

bool LaunchSpec::isValid() const
{
    return !program.isEmpty();
}

LaunchService::LaunchService(QString astreaLaunchProgram)
    : m_astreaLaunchProgram(std::move(astreaLaunchProgram))
{
}

LaunchSpec LaunchService::fileLaunch(const QString &path) const
{
    return makeLaunch(m_astreaLaunchProgram, EXPLORER_LAUNCH_FILE, path);
}

LaunchSpec LaunchService::desktopLaunch(const QString &path) const
{
    return makeLaunch(m_astreaLaunchProgram, EXPLORER_LAUNCH_DESKTOP, path);
}

LaunchSpec LaunchService::desktopLaunch(
    const QString &desktopFile,
    const QString &targetPath) const
{
    return desktopLaunch(desktopFile, {targetPath});
}

LaunchSpec LaunchService::desktopLaunch(
    const QString &desktopFile,
    const QStringList &targetFiles,
    const QStringList &targetUrls) const
{
    return makeLaunch(m_astreaLaunchProgram, EXPLORER_LAUNCH_DESKTOP_TARGETS, desktopFile, targetFiles, targetUrls);
}

LaunchSpec LaunchService::windowsLaunch(const QString &path) const
{
    return makeLaunch(m_astreaLaunchProgram, EXPLORER_LAUNCH_WINDOWS, path);
}

QVariantMap LaunchService::windowsProfile(const QString &path) const
{
    if (m_astreaLaunchProgram.isEmpty() || path.isEmpty())
        return {};
    return QJsonDocument::fromJson(
               runLauncher(m_astreaLaunchProgram, {QStringLiteral("exe-profile"), path}, nullptr))
        .object()
        .toVariantMap();
}

bool LaunchService::saveWindowsProfile(
    const QString &path, const QVariantMap &profile, QString *error) const
{
    if (m_astreaLaunchProgram.isEmpty() || path.isEmpty()) {
        if (error)
            *error = QStringLiteral("launcher_missing");
        return false;
    }
    const QString json = QString::fromUtf8(
        QJsonDocument(QJsonObject::fromVariantMap(profile)).toJson(QJsonDocument::Compact));
    QString failure;
    runLauncher(m_astreaLaunchProgram, {QStringLiteral("exe-profile-set"), path, json}, &failure);
    if (error)
        *error = failure;
    return failure.isEmpty();
}

QVariantMap LaunchService::protonVersions() const
{
    if (m_astreaLaunchProgram.isEmpty())
        return {};
    return QJsonDocument::fromJson(
               runLauncher(m_astreaLaunchProgram, {QStringLiteral("proton-list")}, nullptr))
        .object()
        .toVariantMap();
}

LaunchResult LaunchService::launch(const LaunchSpec &spec) const
{
    const auto invalid = explorer_launch_error(spec.isValid(), explorer_launch_program_missing(
        {spec.program.utf16(), size_t(spec.program.size())}));
    if (invalid.len != 0)
        return {false, 0, Backend::ProtocolBridge::string(invalid)};

    qint64 processId = 0;
    if (!QProcess::startDetached(spec.program, spec.arguments, QString(), &processId)) {
        return {false, 0, QStringLiteral("launch_failed")};
    }
    return {true, processId, {}};
}

} // namespace Astrea::Explorer::Native::Services
