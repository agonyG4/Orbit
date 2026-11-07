#include "services/windows_launch_controller.h"

#include <QFileInfo>
#include <QPointer>
#include <QStringDecoder>

namespace Astrea::Explorer::Native::Services {

namespace {

ExplorerCoreString rawBytes(const QByteArray &value)
{
    return {reinterpret_cast<const uint8_t *>(value.constData()), size_t(value.size())};
}

ExplorerDirectoryKey nativeString(const QString &value)
{
    return {value.utf16(), size_t(value.size())};
}

QString qtString(ExplorerCoreString value)
{
    if (value.len == 0)
        return {};
    QStringDecoder decoder(QStringDecoder::Utf8, QStringConverter::Flag::ConvertInitialBom);
    return decoder(QByteArrayView(reinterpret_cast<const char *>(value.data), qsizetype(value.len)));
}

} // namespace

WindowsLaunchController::WindowsLaunchController(QObject *parent)
    : QObject(parent)
    , m_launch(explorer_windows_launch_new(), &explorer_windows_launch_free)
{
    connect(
        &m_process,
        &QProcess::readyReadStandardOutput,
        this,
        &WindowsLaunchController::readStandardOutput);
    connect(
        &m_process,
        &QProcess::readyReadStandardError,
        this,
        &WindowsLaunchController::readStandardError);
    connect(
        &m_process,
        qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
        this,
        &WindowsLaunchController::handleFinished);
    connect(
        &m_process,
        &QProcess::errorOccurred,
        this,
        &WindowsLaunchController::handleProcessError);
}

bool WindowsLaunchController::launch(const LaunchSpec &spec)
{
    const QFileInfo program(spec.program);
    const auto mode = spec.arguments.value(0);
    const auto target = spec.arguments.value(1);
    if (!explorer_windows_launch_begin(
            m_launch.get(), m_process.state() != QProcess::NotRunning, spec.isValid(),
            program.isAbsolute() && !program.isExecutable(), size_t(spec.arguments.size()),
            nativeString(mode), nativeString(target))) {
        emit stateChanged();
        return false;
    }

    m_process.setProgram(spec.program);
    m_process.setArguments(spec.arguments);
    m_process.setProcessChannelMode(QProcess::SeparateChannels);
    const QPointer<WindowsLaunchController> self(this);
    emit stateChanged();
    if (!self)
        return false;
    m_process.start();
    return true;
}

bool WindowsLaunchController::running() const
{
    return explorer_windows_launch_view(m_launch.get()).running;
}

QString WindowsLaunchController::status() const
{
    return qtString(explorer_windows_launch_view(m_launch.get()).status);
}

QString WindowsLaunchController::error() const
{
    return qtString(explorer_windows_launch_view(m_launch.get()).error);
}

QString WindowsLaunchController::runner() const
{
    return qtString(explorer_windows_launch_view(m_launch.get()).runner);
}

QString WindowsLaunchController::machine() const
{
    return qtString(explorer_windows_launch_view(m_launch.get()).machine);
}

QStringList WindowsLaunchController::warnings() const
{
    const auto count = explorer_windows_launch_view(m_launch.get()).warning_count;
    QStringList result;
    result.reserve(qsizetype(count));
    for (size_t i = 0; i < count; ++i)
        result.append(qtString(explorer_windows_launch_warning(m_launch.get(), i)));
    return result;
}

void WindowsLaunchController::readStandardOutput()
{
    explorer_windows_launch_append(m_launch.get(), false, rawBytes(m_process.readAllStandardOutput()));
}

void WindowsLaunchController::readStandardError()
{
    explorer_windows_launch_append(m_launch.get(), true, rawBytes(m_process.readAllStandardError()));
}

void WindowsLaunchController::handleFinished(int exitCode, QProcess::ExitStatus exitStatus)
{
    readStandardOutput();
    readStandardError();
    if (explorer_windows_launch_finish(m_launch.get(), exitStatus == QProcess::NormalExit, exitCode))
        emit stateChanged();
}

void WindowsLaunchController::handleProcessError(QProcess::ProcessError error)
{
    if (error == QProcess::FailedToStart
        && explorer_windows_launch_failed_to_start(m_launch.get(), rawBytes(m_process.errorString().toUtf8()))) {
        emit stateChanged();
    }
}

} // namespace Astrea::Explorer::Native::Services
