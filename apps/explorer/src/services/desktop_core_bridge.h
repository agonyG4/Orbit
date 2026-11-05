#pragma once
#include "desktop_core.h"
#include "services/desktop_application_catalog.h"
#include "services/xdg_paths.h"
#include <QByteArray>
#include <QStringDecoder>
#include <memory>
#include <vector>

namespace Astrea::Explorer::Native::Services::CoreBridge {
inline ExplorerCoreString string(const QByteArray &value) {
    return {reinterpret_cast<const uint8_t *>(value.constData()), size_t(value.size())};
}
inline QString string(ExplorerCoreString value) {
    if (value.len == 0)
        return {};
    QStringDecoder decoder(QStringDecoder::Utf8, QStringConverter::Flag::ConvertInitialBom);
    return decoder(
        QByteArrayView(reinterpret_cast<const char *>(value.data), qsizetype(value.len)));
}
inline void require(int32_t status) {
    if (status != EXPLORER_CORE_OK)
        qFatal("Explorer desktop core failed with status %d", status);
}
inline bool accepted(int32_t status) {
    if (status == EXPLORER_CORE_PANIC)
        qFatal("Explorer desktop core panicked");
    return status == EXPLORER_CORE_OK;
}
struct Strings {
    std::vector<QByteArray> bytes;
    std::vector<ExplorerCoreString> views;
    explicit Strings(const QStringList &values) {
        bytes.reserve(size_t(values.size()));
        for (const auto &value : values)
            bytes.push_back(value.toUtf8());
        views.reserve(bytes.size());
        for (const auto &value : bytes)
            views.push_back(string(value));
    }
    ExplorerCoreStringList view() const { return {views.data(), views.size()}; }
};
inline QStringList strings(ExplorerCoreStringList values) {
    QStringList result;
    result.reserve(qsizetype(values.len));
    for (size_t index = 0; index < values.len; ++index)
        result.append(string(values.items[index]));
    return result;
}
struct Paths {
    QByteArray home, config, data, state, cache, desktop;
    Strings configDirs, dataDirs;
    explicit Paths(const XdgPaths &p)
        : home(p.home.toUtf8()), config(p.configHome.toUtf8()), data(p.dataHome.toUtf8()),
          state(p.stateHome.toUtf8()), cache(p.cacheHome.toUtf8()),
          desktop(p.currentDesktop.toUtf8()), configDirs(p.configDirs), dataDirs(p.dataDirs) {}
    ExplorerXdgPaths view() const {
        return {string(home),  string(config),  string(data),      string(state),
                string(cache), string(desktop), configDirs.view(), dataDirs.view()};
    }
};
inline XdgPaths paths(const ExplorerXdgPaths &p) {
    return {string(p.home),       string(p.config_home),    strings(p.config_dirs),
            string(p.data_home),  strings(p.data_dirs),     string(p.state_home),
            string(p.cache_home), string(p.current_desktop)};
}
inline DesktopApplication application(const ExplorerDesktopApplication &a) {
    return {string(a.id),   string(a.name),        string(a.icon), string(a.path), string(a.exec),
            string(a.kind), strings(a.mime_types), a.hidden,       a.no_display};
}
struct Application {
    QByteArray id, name, icon, path, exec, kind;
    Strings mime;
    bool hidden, noDisplay;
    explicit Application(const DesktopApplication &a)
        : id(a.id.toUtf8()), name(a.name.toUtf8()), icon(a.icon.toUtf8()),
          path(a.desktopFile.toUtf8()), exec(a.exec.toUtf8()), kind(a.type.toUtf8()),
          mime(a.mimeTypes), hidden(a.hidden), noDisplay(a.noDisplay) {}
    ExplorerDesktopApplication view() const {
        return {string(id),   string(name), string(icon), string(path), string(exec),
                string(kind), mime.view(),  hidden,       noDisplay};
    }
};
using Catalog = std::unique_ptr<ExplorerDesktopCatalog, decltype(&explorer_desktop_catalog_free)>;
inline Catalog importCatalog(const DesktopApplicationCatalog::Snapshot &snapshot) {
    std::vector<Application> owned;
    owned.reserve(size_t(snapshot.size()));
    QStringList keys;
    for (auto it = snapshot.cbegin(); it != snapshot.cend(); ++it) {
        owned.emplace_back(it.value());
        keys.append(it.key());
    }
    const Strings lookupKeys(keys);
    std::vector<ExplorerDesktopApplication> views;
    views.reserve(owned.size());
    for (const auto &entry : owned)
        views.push_back(entry.view());
    ExplorerDesktopCatalog *result = nullptr;
    require(explorer_desktop_catalog_import(views.data(), views.size(), lookupKeys.view(), &result));
    return Catalog(result, &explorer_desktop_catalog_free);
}
inline QString ownedString(ExplorerCoreBytes bytes) {
    const auto result = string(ExplorerCoreString{bytes.data, bytes.len});
    explorer_core_bytes_free(bytes);
    return result;
}
inline QStringList ownedStrings(ExplorerDesktopStrings *snapshot) {
    const auto result = strings(explorer_desktop_strings_view(snapshot).values);
    explorer_desktop_strings_free(snapshot);
    return result;
}
} // namespace Astrea::Explorer::Native::Services::CoreBridge
