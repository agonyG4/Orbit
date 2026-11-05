#include "services/mime_apps_service.h"
#include "services/desktop_core_bridge.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QSaveFile>
#include <QScopeGuard>

namespace Astrea::Explorer::Native::Services {
MimeAppsService::MimeAppsService(QString filePath, int lockTimeoutMs, XdgPaths paths)
    : m_filePathWasExplicit(!filePath.trimmed().isEmpty()), m_lockTimeoutMs(lockTimeoutMs),
      m_paths(std::move(paths)) {
    m_filePath = m_filePathWasExplicit
                     ? std::move(filePath)
                     : QDir(m_paths.configHome).filePath(QStringLiteral("mimeapps.list"));
}
void MimeAppsService::setCatalog(const DesktopApplicationCatalog *catalog) {
    m_catalogService = catalog;
}
const DesktopApplicationCatalog::Snapshot &MimeAppsService::catalog() const {
    if (m_catalogService && m_catalogService->ready())
        return m_catalogService->snapshot();
    if (!m_fallbackCatalogReady) {
        m_fallbackCatalog = DesktopApplicationCatalog::build(m_paths);
        m_fallbackCatalogReady = true;
    }
    return m_fallbackCatalog;
}
const ExplorerDesktopCatalog *MimeAppsService::coreCatalog() const {
    const auto &snapshot = catalog();
    if (m_coreSource != &snapshot || !m_coreCatalog) {
        auto core = CoreBridge::importCatalog(snapshot);
        m_coreCatalog =
            std::shared_ptr<ExplorerDesktopCatalog>(core.release(), &explorer_desktop_catalog_free);
        m_coreSource = &snapshot;
    }
    return m_coreCatalog.get();
}
QStringList MimeAppsService::searchPaths() const {
    return m_filePathWasExplicit ? QStringList{m_filePath} : m_paths.mimeAppsSearchPaths();
}
QStringList MimeAppsService::query(const QString &mime, bool defaults) const {
    const QByteArray value = mime.toUtf8();
    const CoreBridge::Strings paths(searchPaths());
    ExplorerDesktopStrings *result = nullptr;
    CoreBridge::require(explorer_mime_query(CoreBridge::string(value), paths.view(), coreCatalog(),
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
    const auto *catalog = coreCatalog();
    bool valid = false;
    CoreBridge::require(explorer_mime_valid_default(
        CoreBridge::string(encodedMime), CoreBridge::string(encodedId), catalog, &valid));
    if (!valid)
        return false;
    const QFileInfo info(m_filePath);
    if (!QDir().mkpath(info.absolutePath()))
        return false;
    QLockFile lock(m_filePath + QStringLiteral(".lock"));
    lock.setStaleLockTime(10000);
    if (!lock.tryLock(m_lockTimeoutMs))
        return false;
    // Keep the existing Qt lock protocol and read inside the critical section:
    // Rust edits the latest contents, not a snapshot read before taking the lock.
    QFile input(m_filePath);
    QByteArray current;
    if (input.open(QIODevice::ReadOnly))
        current = QString::fromUtf8(input.readAll()).toUtf8();
    ExplorerCoreBytes prepared{};
    if (!CoreBridge::accepted(
            explorer_mime_update(CoreBridge::string(current), CoreBridge::string(encodedMime),
                                 CoreBridge::string(encodedId), catalog, &prepared)))
        return false;
    const auto release = qScopeGuard([prepared] { explorer_core_bytes_free(prepared); });
    QSaveFile output(m_filePath);
    if (!output.open(QIODevice::WriteOnly))
        return false;
    if (output.write(reinterpret_cast<const char *>(prepared.data), qint64(prepared.len)) !=
        qint64(prepared.len))
        return false;
    return output.commit();
}
QString MimeAppsService::filePath() const { return m_filePath; }
} // namespace Astrea::Explorer::Native::Services
