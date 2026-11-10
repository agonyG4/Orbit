#include "services/settings_service.h"

#include <cstring>
#include <utility>
#include <memory>

#include "settings_core.h"

#include <QByteArray>
#include <QFileInfo>
#include <QLockFile>
#include <QSettings>

namespace Astrea::Explorer::Native::Services {

namespace {

QString qtString(ExplorerDirectoryKey value)
{
    if (value.len == 0)
        return {};
    QString result(qsizetype(value.len), Qt::Uninitialized);
    std::memcpy(result.data(), value.data, value.len * sizeof(uint16_t));
    return result;
}

ExplorerDirectoryKey nativeString(const QString &value)
{
    return {value.utf16(), size_t(value.size())};
}

bool rustCanRepresentPath(const QString &path)
{
    if (path.contains(QChar(0))) return false;
    const QByteArray utf8 = path.toUtf8();
    return QString::fromUtf8(utf8) == path;
}

void apply(ExplorerSettings &result, const ExplorerSettingsView &view);

ExplorerSettings loadWithQSettings(const QString &path)
{
    QSettings settings(path, QSettings::IniFormat);
    settings.beginGroup(QStringLiteral("Explorer"));
    struct Context { QSettings &settings; QString text; } context{settings, {}};
    const auto read = [](void *opaque, const char *key, uint8_t kind,
                         ExplorerDirectoryKey *text, bool *boolean, double *number) {
        auto &ctx = *static_cast<Context *>(opaque);
        const auto name = QString::fromLatin1(key);
        if (!ctx.settings.contains(name)) return false;
        const auto value = ctx.settings.value(name);
        switch (kind) {
        case 0: ctx.text = value.toString(); *text = nativeString(ctx.text); break;
        case 1: *boolean = value.toBool(); break;
        case 2: *number = value.toDouble(); break;
        default: return false;
        }
        return true;
    };
    const std::unique_ptr<StoredSettings, decltype(&explorer_settings_loaded_free)> loaded(
        explorer_settings_load(&context, read), &explorer_settings_loaded_free);
    if (!loaded) qFatal("Could not load Explorer settings core");
    ExplorerSettings result;
    apply(result, explorer_settings_loaded_view(loaded.get()));
    settings.endGroup();
    return result;
}

bool saveWithQSettings(const QString &path, const ExplorerSettingsView &view)
{
    QSettings settings(path, QSettings::IniFormat);
    settings.beginGroup(QStringLiteral("Explorer"));
    const auto write = [](void *opaque, const char *key, uint8_t kind,
                          ExplorerDirectoryKey text, bool boolean, double number) {
        auto &target = *static_cast<QSettings *>(opaque);
        const auto name = QString::fromLatin1(key);
        switch (kind) {
        case 0: target.setValue(name, qtString(text)); break;
        case 1: target.setValue(name, boolean); break;
        case 2: target.setValue(name, number); break;
        }
    };
    if (!explorer_settings_save(&view, &settings, write)) return false;
    settings.endGroup();
    settings.sync();
    return settings.status() == QSettings::NoError;
}

void apply(ExplorerSettings &result, const ExplorerSettingsView &view)
{
    result.currentPath = qtString(view.current_path);
    result.showPreview = view.flags & EXPLORER_SETTINGS_SHOW_PREVIEW;
    result.previewsEnabled = view.flags & EXPLORER_SETTINGS_PREVIEWS_ENABLED;
    result.viewMode = qtString(view.view_mode);
    result.sortField = qtString(view.sort_field);
    result.sortAscending = view.flags & EXPLORER_SETTINGS_SORT_ASCENDING;
    result.showHidden = view.flags & EXPLORER_SETTINGS_SHOW_HIDDEN;
    result.foldersFirst = view.flags & EXPLORER_SETTINGS_FOLDERS_FIRST;
    result.groupingEnabled = view.flags & EXPLORER_SETTINGS_GROUPING_ENABLED;
    result.zoomLevel = view.zoom;
    result.autoMountDeviceIdsJson = qtString(view.auto_mount);
    result.sidebarFavoritesJson = qtString(view.favorites);
    result.sidebarHiddenDefaultFavoritesJson = qtString(view.hidden_favorites);
}

} // namespace

ExplorerSettings::ExplorerSettings()
{
    apply(*this, explorer_settings_defaults());
}

SettingsService::SettingsService(QString filePath)
    : m_filePath(std::move(filePath))
{
}

ExplorerSettings SettingsService::load() const
{
    if (!rustCanRepresentPath(m_filePath)) return loadWithQSettings(m_filePath);
    QSettings qtSettings(m_filePath, QSettings::IniFormat);
    qtSettings.sync();
    if (qtSettings.status() != QSettings::NoError) return loadWithQSettings(m_filePath);
    const QByteArray path = m_filePath.toUtf8();
    const std::unique_ptr<StoredSettings, decltype(&explorer_settings_loaded_free)> loaded(
        explorer_settings_load_ini(path.constData()), &explorer_settings_loaded_free);
    if (!loaded) return loadWithQSettings(m_filePath);
    ExplorerSettings result;
    apply(result, explorer_settings_loaded_view(loaded.get()));
    return result;
}

bool SettingsService::save(const ExplorerSettings &settingsToSave) const
{
    const auto &s = settingsToSave;
    const ExplorerSettingsView view{nativeString(s.currentPath), nativeString(s.viewMode),
        nativeString(s.sortField), nativeString(s.autoMountDeviceIdsJson),
        nativeString(s.sidebarFavoritesJson), nativeString(s.sidebarHiddenDefaultFavoritesJson),
        s.zoomLevel, uint32_t((s.showPreview ? EXPLORER_SETTINGS_SHOW_PREVIEW : 0)
        | (s.previewsEnabled ? EXPLORER_SETTINGS_PREVIEWS_ENABLED : 0)
        | (s.sortAscending ? EXPLORER_SETTINGS_SORT_ASCENDING : 0)
        | (s.showHidden ? EXPLORER_SETTINGS_SHOW_HIDDEN : 0)
        | (s.foldersFirst ? EXPLORER_SETTINGS_FOLDERS_FIRST : 0)
        | (s.groupingEnabled ? EXPLORER_SETTINGS_GROUPING_ENABLED : 0))};
    QSettings qtSettings(m_filePath, QSettings::IniFormat);
    qtSettings.sync();
    if (qtSettings.status() != QSettings::NoError) return saveWithQSettings(m_filePath, view);
    if (!rustCanRepresentPath(m_filePath)) return saveWithQSettings(m_filePath, view);
    const QByteArray path = m_filePath.toUtf8();
    QLockFile lock(m_filePath + QStringLiteral(".lock"));
    if (!lock.tryLock(0)) return saveWithQSettings(m_filePath, view);
    if (!explorer_settings_ini_compatible(path.constData())) {
        lock.unlock();
        return saveWithQSettings(m_filePath, view);
    }
    const bool saved = explorer_settings_save_ini(path.constData(), &view);
    lock.unlock();
    return saved || saveWithQSettings(m_filePath, view);
}

QString SettingsService::filePath() const
{
    return m_filePath;
}

} // namespace Astrea::Explorer::Native::Services
