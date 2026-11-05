#include "services/desktop_file_id.h"
#include "services/desktop_core_bridge.h"

namespace Astrea::Explorer::Native::Services {
QString DesktopFileId::fromPath(const QString &desktopFile, const QStringList &applicationRoots) {
    const QByteArray path = desktopFile.toUtf8();
    const CoreBridge::Strings roots(applicationRoots.isEmpty() ? DesktopFileId::applicationRoots()
                                                               : applicationRoots);
    ExplorerCoreBytes result{};
    CoreBridge::require(
        explorer_desktop_id_from_path(CoreBridge::string(path), roots.view(), &result));
    return CoreBridge::ownedString(result);
}
QString DesktopFileId::normalize(const QString &desktopId) {
    const QByteArray id = desktopId.toUtf8();
    ExplorerCoreBytes result{};
    CoreBridge::require(explorer_desktop_normalize_id(CoreBridge::string(id), &result));
    return CoreBridge::ownedString(result);
}
QStringList DesktopFileId::applicationRoots() {
    return applicationRoots(XdgPaths::fromEnvironment());
}
QStringList DesktopFileId::applicationRoots(const XdgPaths &paths) {
    return paths.applicationRoots();
}
} // namespace Astrea::Explorer::Native::Services
