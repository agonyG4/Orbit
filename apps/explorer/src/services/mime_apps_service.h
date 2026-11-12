#pragma once

#include <memory>
#include "desktop_core.h"
#include <QString>
#include <QStringList>

#include "services/desktop_application_catalog.h"
#include "services/xdg_paths.h"

namespace Astrea::Explorer::Native::Services {

class MimeAppsService final
{
public:
    explicit MimeAppsService(
        QString filePath = {},
        int lockTimeoutMs = 5000,
        XdgPaths paths = XdgPaths::fromEnvironment());

    QStringList defaultsForMime(const QString &mime) const;
    QStringList associationsForMime(const QString &mime) const;
    bool setDefault(const QString &mime, const QString &desktopId) const;
    void setCatalog(const DesktopApplicationCatalog *catalog);

    QString filePath() const;

private:
    const DesktopApplicationCatalog::Snapshot &catalog() const;
    const ExplorerDesktopCatalog *coreCatalog() const;
    QStringList searchPaths() const;
    QStringList query(const QString &mime, bool defaults) const;

    QString m_filePath;
    int m_lockTimeoutMs = 5000;
    XdgPaths m_paths;
    std::shared_ptr<ExplorerMimePathSelection> m_pathSelection;
    const DesktopApplicationCatalog *m_catalogService = nullptr;
    mutable DesktopApplicationCatalog::Snapshot m_fallbackCatalog;
    mutable bool m_fallbackCatalogReady = false;
    mutable const DesktopApplicationCatalog::Snapshot *m_coreSource = nullptr;
    mutable std::shared_ptr<ExplorerDesktopCatalog> m_coreCatalog;
};

} // namespace Astrea::Explorer::Native::Services
