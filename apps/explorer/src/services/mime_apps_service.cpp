#include "services/mime_apps_service.h"
#include "services/desktop_core_bridge.h"
#include <QDir>
#include <QLockFile>

namespace Astrea::Explorer::Native::Services {
MimeAppsService::MimeAppsService(QString filePath, int lockTimeoutMs, XdgPaths paths)
    : m_lockTimeoutMs(lockTimeoutMs),
      m_paths(std::move(paths)) {
    ExplorerMimePathSelection *selection = nullptr;
    CoreBridge::require(explorer_mime_path_selection_new(
        {reinterpret_cast<const uint16_t *>(filePath.utf16()), size_t(filePath.size())},
        &selection));
    m_pathSelection = std::shared_ptr<ExplorerMimePathSelection>(
        selection, &explorer_mime_path_selection_free);
    m_filePath = explorer_mime_path_selection_is_explicit(m_pathSelection.get())
                     ? std::move(filePath)
                     : QDir(m_paths.configHome).filePath(QStringLiteral("mimeapps.list"));
}
void MimeAppsService::setCatalog(const DesktopApplicationCatalog *catalog) {
    m_catalogService = catalog;
}
std::shared_ptr<ExplorerDesktopCatalog> MimeAppsService::coreCatalog() const {
    if (m_catalogService && m_catalogService->ready()) {
        const auto &snapshot = m_catalogService->snapshot();
        if (m_coreSource != &snapshot || !m_coreCatalog) {
            auto core = CoreBridge::importCatalog(snapshot);
            m_coreCatalog = std::shared_ptr<ExplorerDesktopCatalog>(
                core.release(), &explorer_desktop_catalog_free);
            m_coreSource = &snapshot;
        }
        return m_coreCatalog;
    }
    m_coreSource = nullptr;
    if (!m_fallbackCoreCatalog) {
        const CoreBridge::Strings roots(m_paths.applicationRoots());
        ExplorerDesktopCatalog *core = nullptr;
        CoreBridge::require(explorer_desktop_build(roots.view(), &core));
        m_fallbackCoreCatalog = std::shared_ptr<ExplorerDesktopCatalog>(
            core, &explorer_desktop_catalog_free);
    }
    return m_fallbackCoreCatalog;
}
QStringList MimeAppsService::searchPaths() const {
    return explorer_mime_path_selection_is_explicit(m_pathSelection.get())
               ? QStringList{m_filePath}
               : m_paths.mimeAppsSearchPaths();
}
QStringList MimeAppsService::query(const QString &mime, bool defaults) const {
    const QByteArray value = mime.toUtf8();
    const CoreBridge::Strings paths(searchPaths());
    const auto catalog = coreCatalog();
    ExplorerDesktopStrings *result = nullptr;
    CoreBridge::require(explorer_mime_query(CoreBridge::string(value), paths.view(), catalog.get(),
                                            defaults, &result));
    return CoreBridge::ownedStrings(result);
}
QStringList MimeAppsService::defaultsForMime(const QString &mime) const {
    return query(mime, true);
}
QStringList MimeAppsService::associationsForMime(const QString &mime) const {
    return query(mime, false);
}
bool MimeAppsService::setDefault(const QString &mime, const QString &desktopId) const {
    const QByteArray encodedMime = mime.toUtf8(), encodedId = desktopId.toUtf8();
    const auto catalog = coreCatalog();
    bool valid = false;
    CoreBridge::require(explorer_mime_valid_default(
        CoreBridge::string(encodedMime), CoreBridge::string(encodedId), catalog.get(), &valid));
    if (!valid)
        return false;
    const QByteArray path = m_filePath.toUtf8();
    if (!CoreBridge::accepted(explorer_mime_prepare_directory(CoreBridge::string(path))))
        return false;
    QLockFile lock(m_filePath + QStringLiteral(".lock"));
    lock.setStaleLockTime(10000);
    if (!lock.tryLock(m_lockTimeoutMs))
        return false;
    return CoreBridge::accepted(explorer_mime_update_file(
        CoreBridge::string(path), CoreBridge::string(encodedMime), CoreBridge::string(encodedId),
        catalog.get()));
}
QString MimeAppsService::filePath() const { return m_filePath; }
} // namespace Astrea::Explorer::Native::Services
