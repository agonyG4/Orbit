#include "services/settings_service.h"

#include <cstring>
#include <utility>

#include "settings_core.h"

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

} // namespace

ExplorerSettings::ExplorerSettings()
{
    const auto defaults = explorer_settings_defaults();
    currentPath = qtString(defaults.current_path);
    showPreview = defaults.flags & EXPLORER_SETTINGS_SHOW_PREVIEW;
    previewsEnabled = defaults.flags & EXPLORER_SETTINGS_PREVIEWS_ENABLED;
    viewMode = qtString(defaults.view_mode);
    sortField = qtString(defaults.sort_field);
    sortAscending = defaults.flags & EXPLORER_SETTINGS_SORT_ASCENDING;
    showHidden = defaults.flags & EXPLORER_SETTINGS_SHOW_HIDDEN;
    foldersFirst = defaults.flags & EXPLORER_SETTINGS_FOLDERS_FIRST;
    groupingEnabled = defaults.flags & EXPLORER_SETTINGS_GROUPING_ENABLED;
    zoomLevel = defaults.zoom;
    autoMountDeviceIdsJson = qtString(defaults.auto_mount);
    sidebarFavoritesJson = qtString(defaults.favorites);
    sidebarHiddenDefaultFavoritesJson = qtString(defaults.hidden_favorites);
}

SettingsService::SettingsService(QString filePath)
    : m_filePath(std::move(filePath))
{
}

ExplorerSettings SettingsService::load() const
{
    ExplorerSettings defaults;
    QSettings settings(m_filePath, QSettings::IniFormat);
    settings.beginGroup(QStringLiteral("Explorer"));

    ExplorerSettings result;
    result.currentPath = settings.value(QStringLiteral("currentPath"), defaults.currentPath)
                             .toString();
    result.showPreview = settings.value(QStringLiteral("showPreview"), defaults.showPreview)
                             .toBool();
    result.previewsEnabled = settings.value(QStringLiteral("previewsEnabled"), defaults.previewsEnabled).toBool();
    result.viewMode = settings.value(QStringLiteral("viewMode"), defaults.viewMode).toString();
    result.sortField = settings.value(QStringLiteral("sortField"), defaults.sortField).toString();
    result.sortAscending = settings.value(QStringLiteral("sortAsc"), defaults.sortAscending)
                               .toBool();
    result.showHidden = settings.value(QStringLiteral("showHidden"), defaults.showHidden)
                            .toBool();
    result.foldersFirst = settings.value(QStringLiteral("foldersFirst"), defaults.foldersFirst)
                              .toBool();
    result.groupingEnabled = settings
                                 .value(QStringLiteral("groupingEnabled"), defaults.groupingEnabled)
                                 .toBool();
    result.zoomLevel = settings.value(QStringLiteral("zoomLevel"), defaults.zoomLevel).toDouble();
    result.autoMountDeviceIdsJson = settings
                                        .value(
                                            QStringLiteral("autoMountDeviceIdsJson"),
                                            defaults.autoMountDeviceIdsJson)
                                        .toString();
    result.sidebarFavoritesJson = settings
                                      .value(
                                          QStringLiteral("sidebarFavoritesJson"),
                                          defaults.sidebarFavoritesJson)
                                      .toString();
    result.sidebarHiddenDefaultFavoritesJson = settings
                                                   .value(
                                                       QStringLiteral(
                                                           "sidebarHiddenDefaultFavoritesJson"),
                                                       defaults.sidebarHiddenDefaultFavoritesJson)
                                                   .toString();
    settings.endGroup();
    return result;
}

bool SettingsService::save(const ExplorerSettings &settingsToSave) const
{
    QSettings settings(m_filePath, QSettings::IniFormat);
    settings.beginGroup(QStringLiteral("Explorer"));
    settings.setValue(QStringLiteral("currentPath"), settingsToSave.currentPath);
    settings.setValue(QStringLiteral("showPreview"), settingsToSave.showPreview);
    settings.setValue(QStringLiteral("previewsEnabled"), settingsToSave.previewsEnabled);
    settings.setValue(QStringLiteral("viewMode"), settingsToSave.viewMode);
    settings.setValue(QStringLiteral("sortField"), settingsToSave.sortField);
    settings.setValue(QStringLiteral("sortAsc"), settingsToSave.sortAscending);
    settings.setValue(QStringLiteral("showHidden"), settingsToSave.showHidden);
    settings.setValue(QStringLiteral("foldersFirst"), settingsToSave.foldersFirst);
    settings.setValue(QStringLiteral("groupingEnabled"), settingsToSave.groupingEnabled);
    settings.setValue(QStringLiteral("zoomLevel"), settingsToSave.zoomLevel);
    settings.setValue(
        QStringLiteral("autoMountDeviceIdsJson"),
        settingsToSave.autoMountDeviceIdsJson);
    settings.setValue(
        QStringLiteral("sidebarFavoritesJson"),
        settingsToSave.sidebarFavoritesJson);
    settings.setValue(
        QStringLiteral("sidebarHiddenDefaultFavoritesJson"),
        settingsToSave.sidebarHiddenDefaultFavoritesJson);
    settings.endGroup();
    settings.sync();
    return settings.status() == QSettings::NoError;
}

QString SettingsService::filePath() const
{
    return m_filePath;
}

} // namespace Astrea::Explorer::Native::Services
