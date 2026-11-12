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
    std::shared_ptr<ExplorerDesktopCatalog> coreCatalog() const;
    QStringList searchPaths() const;
    QStringList query(const QString &mime, bool defaults) const;

    QString m_filePath;
    int m_lockTimeoutMs = 5000;
    XdgPaths m_paths;
    std::shared_ptr<ExplorerMimePathSelection> m_pathSelection;
    const DesktopApplicationCatalog *m_catalogService = nullptr;
    mutable const DesktopApplicationCatalog::Snapshot *m_coreSource = nullptr;
    mutable std::shared_ptr<ExplorerDesktopCatalog> m_coreCatalog;
    mutable std::shared_ptr<ExplorerDesktopCatalog> m_fallbackCoreCatalog;
};

} // namespace Astrea::Explorer::Native::Services
