#pragma once

#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

namespace Astrea::Explorer::Native::Services {

struct LaunchSpec
{
    QString program;
    QStringList arguments;

    bool isValid() const;
};

struct LaunchResult
{
    bool started = false;
    qint64 processId = 0;
    QString error;
};

class LaunchService final
{
public:
    explicit LaunchService(QString astreaLaunchProgram);

    LaunchSpec fileLaunch(const QString &path) const;
    LaunchSpec desktopLaunch(const QString &path) const;
    LaunchSpec desktopLaunch(const QString &desktopFile, const QString &targetPath) const;
    LaunchSpec desktopLaunch(
        const QString &desktopFile,
        const QStringList &targetFiles,
        const QStringList &targetUrls = {}) const;
    LaunchSpec windowsLaunch(const QString &path) const;
    LaunchResult launch(const LaunchSpec &spec) const;

    // Per-executable Windows options, stored and applied by astrea-launch.
    QVariantMap windowsProfile(const QString &path) const;
    bool saveWindowsProfile(const QString &path, const QVariantMap &profile, QString *error = nullptr) const;
    QVariantMap protonVersions() const;

private:
    QString m_astreaLaunchProgram;
};

} // namespace Astrea::Explorer::Native::Services
