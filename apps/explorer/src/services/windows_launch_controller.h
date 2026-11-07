#pragma once

#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <memory>

#include "windows_launch_core.h"

#include "services/launch_service.h"

namespace Astrea::Explorer::Native::Services {

class WindowsLaunchController final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool running READ running NOTIFY stateChanged)
    Q_PROPERTY(QString status READ status NOTIFY stateChanged)
    Q_PROPERTY(QString error READ error NOTIFY stateChanged)
    Q_PROPERTY(QString runner READ runner NOTIFY stateChanged)
    Q_PROPERTY(QString machine READ machine NOTIFY stateChanged)
    Q_PROPERTY(QStringList warnings READ warnings NOTIFY stateChanged)

public:
    explicit WindowsLaunchController(QObject *parent = nullptr);

    bool launch(const LaunchSpec &spec);

    bool running() const;
    QString status() const;
    QString error() const;
    QString runner() const;
    QString machine() const;
    QStringList warnings() const;

signals:
    void stateChanged();

private slots:
    void readStandardOutput();
    void readStandardError();
    void handleFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void handleProcessError(QProcess::ProcessError error);

private:
    std::unique_ptr<ExplorerWindowsLaunch, decltype(&explorer_windows_launch_free)> m_launch;
    QProcess m_process;
};

} // namespace Astrea::Explorer::Native::Services
