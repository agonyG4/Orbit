#pragma once

#include <QDir>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>
#include <QVector>

namespace Astrea::Explorer::Native::Services {

struct MimeAppsLocation
{
    QString path;
    bool desktopSpecific = false;
};

struct XdgPaths
{
    QString home;
    QString configHome;
    QStringList configDirs;
    QString dataHome;
    QStringList dataDirs;
    QString stateHome;
    QString cacheHome;
    QString currentDesktop;

    static XdgPaths fromEnvironment(
        const QProcessEnvironment &environment = QProcessEnvironment::systemEnvironment());
    QStringList applicationRoots() const;
    QStringList desktopNames() const;
    QVector<MimeAppsLocation> mimeAppsSearchLocations() const;
    QStringList mimeAppsSearchPaths() const;
};

} // namespace Astrea::Explorer::Native::Services
