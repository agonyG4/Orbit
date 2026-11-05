#include "services/xdg_paths.h"
#include "services/desktop_core_bridge.h"
#include <QScopeGuard>

namespace Astrea::Explorer::Native::Services {
XdgPaths XdgPaths::fromEnvironment(const QProcessEnvironment &environment) {
    const QStringList keys{QStringLiteral("HOME"),
                           QStringLiteral("XDG_CONFIG_HOME"),
                           QStringLiteral("XDG_CONFIG_DIRS"),
                           QStringLiteral("XDG_DATA_HOME"),
                           QStringLiteral("XDG_DATA_DIRS"),
                           QStringLiteral("XDG_STATE_HOME"),
                           QStringLiteral("XDG_CACHE_HOME"),
                           QStringLiteral("XDG_CURRENT_DESKTOP")};
    QStringList values;
    for (const auto &key : keys)
        values.append(environment.value(key));
    const CoreBridge::Strings names(keys), inputs(values);
    const QByteArray fallback = QDir::homePath().toUtf8();
    ExplorerXdgSnapshot *snapshot = nullptr;
    CoreBridge::require(explorer_xdg_environment(names.view(), inputs.view(),
                                                 CoreBridge::string(fallback), &snapshot));
    const auto release = qScopeGuard([snapshot] { explorer_xdg_free(snapshot); });
    return CoreBridge::paths(explorer_xdg_view(snapshot));
}
QStringList XdgPaths::applicationRoots() const {
    const CoreBridge::Paths input(*this);
    ExplorerDesktopStrings *result = nullptr;
    CoreBridge::require(explorer_xdg_expand(input.view(), 0, &result));
    return CoreBridge::ownedStrings(result);
}
QStringList XdgPaths::desktopNames() const {
    const CoreBridge::Paths input(*this);
    ExplorerDesktopStrings *result = nullptr;
    CoreBridge::require(explorer_xdg_expand(input.view(), 1, &result));
    return CoreBridge::ownedStrings(result);
}
QVector<MimeAppsLocation> XdgPaths::mimeAppsSearchLocations() const {
    const CoreBridge::Paths input(*this);
    ExplorerDesktopStrings *snapshot = nullptr;
    CoreBridge::require(explorer_xdg_expand(input.view(), 2, &snapshot));
    const auto release = qScopeGuard([snapshot] { explorer_desktop_strings_free(snapshot); });
    const auto locations = explorer_desktop_strings_view(snapshot);
    QVector<MimeAppsLocation> result;
    result.reserve(qsizetype(locations.values.len));
    for (size_t index = 0; index < locations.values.len; ++index)
        result.append(
            {CoreBridge::string(locations.values.items[index]), locations.desktop_specific[index]});
    return result;
}
QStringList XdgPaths::mimeAppsSearchPaths() const {
    const CoreBridge::Paths input(*this);
    ExplorerDesktopStrings *result = nullptr;
    CoreBridge::require(explorer_xdg_expand(input.view(), 2, &result));
    return CoreBridge::ownedStrings(result);
}
} // namespace Astrea::Explorer::Native::Services
