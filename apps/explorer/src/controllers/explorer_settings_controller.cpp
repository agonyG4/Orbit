#include "controllers/explorer_settings_controller.h"

#include <QPointer>
#include <QtGlobal>
#include <utility>

#include "device_core.h"
#include "settings_core.h"

#include "controllers/device_controller.h"
#include "controllers/navigation_controller.h"

namespace Astrea::Explorer::Native::Backend {

namespace {

ExplorerSettingsView coreView(const Services::ExplorerSettings &settings)
{
    const auto native = [](const QString &value) -> ExplorerDirectoryKey {
        return {value.utf16(), size_t(value.size())};
    };
    const auto flags = (settings.showPreview ? EXPLORER_SETTINGS_SHOW_PREVIEW : 0)
        | (settings.previewsEnabled ? EXPLORER_SETTINGS_PREVIEWS_ENABLED : 0)
        | (settings.sortAscending ? EXPLORER_SETTINGS_SORT_ASCENDING : 0)
        | (settings.showHidden ? EXPLORER_SETTINGS_SHOW_HIDDEN : 0)
        | (settings.foldersFirst ? EXPLORER_SETTINGS_FOLDERS_FIRST : 0)
        | (settings.groupingEnabled ? EXPLORER_SETTINGS_GROUPING_ENABLED : 0);
    return {native(settings.currentPath), native(settings.viewMode), native(settings.sortField),
            native(settings.autoMountDeviceIdsJson), native(settings.sidebarFavoritesJson),
            native(settings.sidebarHiddenDefaultFavoritesJson), settings.zoomLevel, uint32_t(flags)};
}

QString canonicalAutoMountDeviceIdsJson(const QString &json)
{
    const auto bytes = json.toUtf8();
    ExplorerCoreBytes result {};
    const auto status = explorer_device_canonical_ids(
        {reinterpret_cast<const uint8_t *>(bytes.constData()), size_t(bytes.size())}, &result);
    if (status != EXPLORER_CORE_OK) qFatal("Explorer auto-mount policy failed: %d", status);
    const auto canonical = QString::fromUtf8(reinterpret_cast<const char *>(result.data), qsizetype(result.len));
    explorer_core_bytes_free(result);
    return canonical;
}

} // namespace

ExplorerSettingsController::ExplorerSettingsController(
    Services::SettingsService *settingsService,
    QObject *parent)
    : QObject(parent)
    , m_settingsService(settingsService)
{
    if (m_settingsService != nullptr) {
        m_settings = m_settingsService->load();
        auto next = m_settings;
        next.autoMountDeviceIdsJson = canonicalAutoMountDeviceIdsJson(next.autoMountDeviceIdsJson);
        applySettings(std::move(next), false);
    }
}

const Services::ExplorerSettings &ExplorerSettingsController::settings() const
{
    return m_settings;
}

bool ExplorerSettingsController::showPreview() const
{
    return m_settings.showPreview;
}

QString ExplorerSettingsController::viewMode() const
{
    return m_settings.viewMode;
}

QString ExplorerSettingsController::sortField() const
{
    return m_settings.sortField;
}

bool ExplorerSettingsController::sortAscending() const
{
    return m_settings.sortAscending;
}

bool ExplorerSettingsController::showHidden() const
{
    return m_settings.showHidden;
}

bool ExplorerSettingsController::foldersFirst() const
{
    return m_settings.foldersFirst;
}

bool ExplorerSettingsController::groupingEnabled() const
{
    return m_settings.groupingEnabled;
}

double ExplorerSettingsController::zoomLevel() const
{
    return m_settings.zoomLevel;
}

QString ExplorerSettingsController::currentPath() const
{
    return m_settings.currentPath;
}

QString ExplorerSettingsController::autoMountDeviceIdsJson() const
{
    return m_devices == nullptr
        ? m_settings.autoMountDeviceIdsJson
        : m_devices->autoMountDeviceIdsJson();
}

QString ExplorerSettingsController::sidebarFavoritesJson() const
{
    return m_settings.sidebarFavoritesJson;
}

QString ExplorerSettingsController::sidebarHiddenDefaultFavoritesJson() const
{
    return m_settings.sidebarHiddenDefaultFavoritesJson;
}

void ExplorerSettingsController::bindNavigation(NavigationController *navigation)
{
    if (m_navigation == navigation) {
        return;
    }
    m_navigation = navigation;
    if (m_navigation == nullptr) {
        return;
    }

    m_navigation->setPreviews(m_settings.previewsEnabled);
    m_navigation->setShowHidden(m_settings.showHidden);
    m_navigation->setSortField(m_settings.sortField);
    m_navigation->setSortAscending(m_settings.sortAscending);
    m_navigation->setFoldersFirst(m_settings.foldersFirst);

    connect(
        m_navigation,
        &NavigationController::listingOptionsChanged,
        this,
        &ExplorerSettingsController::handleListingOptionsChanged);
    connect(
        m_navigation,
        &NavigationController::currentPathChanged,
        this,
        &ExplorerSettingsController::handleCurrentPathChanged);
}

void ExplorerSettingsController::bindDeviceController(DeviceController *devices)
{
    if (m_devices == devices) {
        return;
    }
    m_devices = devices;
    if (m_devices == nullptr) {
        return;
    }

    connect(
        m_devices,
        &DeviceController::autoMountChanged,
        this,
        &ExplorerSettingsController::handleAutoMountChanged);
    m_devices->setAutoMountDeviceIdsJson(m_settings.autoMountDeviceIdsJson);
    handleAutoMountChanged();
}

void ExplorerSettingsController::setShowPreview(bool value)
{
    auto next = m_settings;
    next.showPreview = value;
    applySettings(std::move(next));
}

void ExplorerSettingsController::setViewMode(const QString &value)
{
    auto next = m_settings;
    next.viewMode = value;
    applySettings(std::move(next));
}

void ExplorerSettingsController::setSortField(const QString &value)
{
    if (m_navigation != nullptr) {
        m_navigation->setSortField(value);
        return;
    }
    auto next = m_settings;
    next.sortField = value;
    applySettings(std::move(next));
}

void ExplorerSettingsController::setSortAscending(bool value)
{
    if (m_navigation != nullptr) {
        m_navigation->setSortAscending(value);
        return;
    }
    auto next = m_settings;
    next.sortAscending = value;
    applySettings(std::move(next));
}

void ExplorerSettingsController::setShowHidden(bool value)
{
    if (m_navigation != nullptr) {
        m_navigation->setShowHidden(value);
        return;
    }
    auto next = m_settings;
    next.showHidden = value;
    applySettings(std::move(next));
}

void ExplorerSettingsController::setFoldersFirst(bool value)
{
    if (m_navigation != nullptr) {
        m_navigation->setFoldersFirst(value);
        return;
    }
    auto next = m_settings;
    next.foldersFirst = value;
    applySettings(std::move(next));
}

void ExplorerSettingsController::setGroupingEnabled(bool value)
{
    auto next = m_settings;
    next.groupingEnabled = value;
    applySettings(std::move(next));
}

void ExplorerSettingsController::setZoomLevel(double value)
{
    auto next = m_settings;
    next.zoomLevel = value;
    applySettings(std::move(next));
}

void ExplorerSettingsController::setAutoMountDeviceIdsJson(const QString &json)
{
    if (m_devices != nullptr) {
        m_devices->setAutoMountDeviceIdsJson(json);
        handleAutoMountChanged();
        return;
    }
    auto next = m_settings;
    next.autoMountDeviceIdsJson = canonicalAutoMountDeviceIdsJson(json);
    applySettings(std::move(next));
}

void ExplorerSettingsController::setSidebarFavoritesJson(const QString &json)
{
    auto next = m_settings;
    next.sidebarFavoritesJson = json;
    applySettings(std::move(next));
}

void ExplorerSettingsController::setSidebarHiddenDefaultFavoritesJson(const QString &json)
{
    auto next = m_settings;
    next.sidebarHiddenDefaultFavoritesJson = json;
    applySettings(std::move(next));
}

void ExplorerSettingsController::handleListingOptionsChanged()
{
    if (m_navigation == nullptr) {
        return;
    }

    auto next = m_settings;
    next.previewsEnabled = m_navigation->previews();
    next.sortField = m_navigation->sortField();
    next.sortAscending = m_navigation->sortAscending();
    next.showHidden = m_navigation->showHidden();
    next.foldersFirst = m_navigation->foldersFirst();
    applySettings(std::move(next));
}

void ExplorerSettingsController::handleCurrentPathChanged()
{
    if (!m_navigation)
        return;
    auto next = m_settings;
    next.currentPath = m_navigation->currentPath();
    applySettings(std::move(next));
}

void ExplorerSettingsController::handleAutoMountChanged()
{
    if (!m_devices)
        return;
    auto next = m_settings;
    next.autoMountDeviceIdsJson = m_devices->autoMountDeviceIdsJson();
    applySettings(std::move(next));
}

void ExplorerSettingsController::applySettings(Services::ExplorerSettings next, bool notify)
{
    const auto before = coreView(m_settings);
    const auto after = coreView(next);
    const auto change = explorer_settings_compare(&before, &after);
    if (change.changed == 0)
        return;

    next.zoomLevel = change.zoom;
    m_settings = std::move(next);
    persist();
    if (!notify)
        return;

    using Signal = void (ExplorerSettingsController::*)();
    static constexpr std::pair<ExplorerSettingsField, Signal> signalsByField[] {
        {EXPLORER_SETTINGS_SHOW_PREVIEW, &ExplorerSettingsController::showPreviewChanged},
        {EXPLORER_SETTINGS_VIEW_MODE, &ExplorerSettingsController::viewModeChanged},
        {EXPLORER_SETTINGS_SORT_FIELD, &ExplorerSettingsController::sortFieldChanged},
        {EXPLORER_SETTINGS_SORT_ASCENDING, &ExplorerSettingsController::sortAscendingChanged},
        {EXPLORER_SETTINGS_SHOW_HIDDEN, &ExplorerSettingsController::showHiddenChanged},
        {EXPLORER_SETTINGS_FOLDERS_FIRST, &ExplorerSettingsController::foldersFirstChanged},
        {EXPLORER_SETTINGS_GROUPING_ENABLED, &ExplorerSettingsController::groupingEnabledChanged},
        {EXPLORER_SETTINGS_ZOOM, &ExplorerSettingsController::zoomLevelChanged},
        {EXPLORER_SETTINGS_CURRENT_PATH, &ExplorerSettingsController::currentPathChanged},
        {EXPLORER_SETTINGS_AUTO_MOUNT, &ExplorerSettingsController::autoMountDeviceIdsJsonChanged},
        {EXPLORER_SETTINGS_FAVORITES, &ExplorerSettingsController::sidebarFavoritesJsonChanged},
        {EXPLORER_SETTINGS_HIDDEN_FAVORITES, &ExplorerSettingsController::sidebarHiddenDefaultFavoritesJsonChanged},
    };
    const QPointer<ExplorerSettingsController> self(this);
    for (const auto &[field, signal] : signalsByField) {
        if (!self)
            return;
        if (change.changed & field)
            (this->*signal)();
    }
}

void ExplorerSettingsController::persist()
{
    if (m_settingsService != nullptr) {
        m_settingsService->save(m_settings);
    }
}

} // namespace Astrea::Explorer::Native::Backend
