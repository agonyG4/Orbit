#include "controllers/app_state_facade.h"
#include "backend/backend_protocol_bridge.h"
#include "launch_policy_core.h"
#include "portal_core.h"
#include "settings_core.h"
#include "runtime/startup_trace.h"
#include "runtime/thumbnail_image_provider.h"
#include "services/file_uri_list.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QMimeDatabase>
#include <QUrl>
#include <QVariantMap>

#include <algorithm>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>

#include "controllers/archive_controller.h"
#include "controllers/device_controller.h"
#include "controllers/explorer_settings_controller.h"
#include "controllers/file_operations_controller.h"
#include "controllers/navigation_controller.h"
#include "controllers/open_with_controller.h"
#include "controllers/preview_controller.h"
#include "controllers/thumbnail_preparation_controller.h"
#include "controllers/recent_controller.h"
#include "controllers/selection_controller.h"
#include "controllers/sidebar_favorites_controller.h"
#include "models/directory_model.h"
#include "services/directory_metrics_service.h"
#include "services/filesystem_service.h"
#include "services/icon_theme_service.h"
#include "services/mime_apps_service.h"
#include "services/wallpaper_service.h"
#include "services/windows_launch_controller.h"

namespace Astrea::Explorer::Native::Backend {

namespace {

ExplorerDirectoryKey nativeString(const QString &value)
{
    return {value.utf16(), size_t(value.size())};
}

QString qtString(ExplorerDirectoryKey value)
{
    if (value.len == 0)
        return {};
    QString result(qsizetype(value.len), Qt::Uninitialized);
    std::memcpy(result.data(), value.data, value.len * sizeof(uint16_t));
    return result;
}

template<typename T>
ExplorerFacadeCounts metricsCounts(const T &value)
{
    return {value.bytes, value.fileCount, value.directoryCount, value.unreadableCount,
            value.scannedEntryCount};
}

QString facadePath(uint8_t kind, const QString &runtime, const QString &uid,
                   const QString &xdgData, const QString &home)
{
    const auto runtimeKey = nativeString(runtime);
    const auto uidKey = nativeString(uid);
    const auto xdgKey = nativeString(xdgData);
    const auto homeKey = nativeString(home);
    const size_t length = explorer_facade_path(kind, runtimeKey, uidKey, xdgKey, homeKey, nullptr, 0);
    if (length == std::numeric_limits<size_t>::max())
        return {};
    QString path(qsizetype(length), Qt::Uninitialized);
    if (explorer_facade_path(kind, runtimeKey, uidKey, xdgKey, homeKey,
                             reinterpret_cast<uint16_t *>(path.data()), length) != length)
        return {};
    return path;
}

} // namespace

AppStateFacade::AppStateFacade(AppStateFacadeDependencies dependencies, QObject *parent)
    : QObject(parent)
    , m_navigation(dependencies.navigation)
    , m_selection(dependencies.selection)
    , m_model(dependencies.model)
    , m_previewController(dependencies.preview)
    , m_thumbnailPreparation(dependencies.thumbnailPreparation)
    , m_settingsController(dependencies.settings)
    , m_sidebarFavorites(dependencies.sidebarFavorites)
    , m_archive(dependencies.archive)
    , m_fileOperations(dependencies.fileOperations)
    , m_devices(dependencies.devices)
    , m_recentController(dependencies.recent)
    , m_filesystemService(dependencies.filesystem)
    , m_directoryMetricsService(dependencies.directoryMetrics)
    , m_openWith(dependencies.openWith)
    , m_launchService(dependencies.launch)
    , m_windowsLaunchController(dependencies.windowsLaunch)
    , m_wallpaperService(dependencies.wallpaper)
    , m_mimeAppsService(dependencies.mimeApps)
    , m_iconThemeService(dependencies.iconTheme)
    , m_runtimePaths(std::move(dependencies.runtimePaths))
    , m_metrics(explorer_facade_metrics_new(), &explorer_facade_metrics_free)
{
    Q_ASSERT(m_navigation != nullptr);
    Q_ASSERT(m_selection != nullptr);
    Q_ASSERT(m_model != nullptr);

    if (m_thumbnailPreparation) {
        const auto updatePreparation = [this]() {
            m_thumbnailPreparation->setEnabled(m_navigation->previews());
            m_thumbnailPreparation->setForegroundBusy(m_navigation->loading());
            m_thumbnailPreparation->observeFolder(m_navigation->currentPath(),
                !m_navigation->loading() && m_navigation->loadError().isEmpty()
                && !m_navigation->searchActive() && !m_navigation->remoteDirectoryActive());
        };
        connect(m_navigation, &NavigationController::currentPathChanged, this, updatePreparation);
        connect(m_navigation, &NavigationController::loadingChanged, this, updatePreparation);
        connect(m_navigation, &NavigationController::remoteStateChanged, this, updatePreparation);
        connect(m_navigation, &NavigationController::searchStateChanged, this, updatePreparation);
        connect(m_navigation, &NavigationController::listingOptionsChanged, this, updatePreparation);
        connect(m_navigation, &NavigationController::currentPathChanged, this, &AppStateFacade::thumbnailPreparationModeChanged);
        connect(m_thumbnailPreparation, &ThumbnailPreparationController::policyChanged, this, &AppStateFacade::thumbnailPreparationModeChanged);
        updatePreparation();
    }

    if (m_windowsLaunchController != nullptr) {
        connect(
            m_windowsLaunchController,
            &Services::WindowsLaunchController::stateChanged,
            this,
            &AppStateFacade::windowsLaunchStateChanged);
    }

    if (m_iconThemeService != nullptr) {
        connect(
            m_iconThemeService,
            &Services::IconThemeService::themeChanged,
            this,
            &AppStateFacade::iconThemeChanged);
    }

    if (m_settingsController != nullptr) {
        connect(m_settingsController, &ExplorerSettingsController::showPreviewChanged, this, &AppStateFacade::showPreviewChanged);
        connect(m_settingsController, &ExplorerSettingsController::viewModeChanged, this, &AppStateFacade::viewModeChanged);
        connect(m_settingsController, &ExplorerSettingsController::sortFieldChanged, this, &AppStateFacade::sortFieldChanged);
        connect(m_settingsController, &ExplorerSettingsController::sortAscendingChanged, this, &AppStateFacade::sortAscChanged);
        connect(m_settingsController, &ExplorerSettingsController::showHiddenChanged, this, &AppStateFacade::showHiddenChanged);
        connect(m_settingsController, &ExplorerSettingsController::foldersFirstChanged, this, &AppStateFacade::foldersFirstChanged);
        connect(m_settingsController, &ExplorerSettingsController::groupingEnabledChanged, this, &AppStateFacade::groupingEnabledChanged);
        connect(m_settingsController, &ExplorerSettingsController::zoomLevelChanged, this, &AppStateFacade::zoomLevelChanged);
        connect(m_settingsController, &ExplorerSettingsController::autoMountDeviceIdsJsonChanged, this, &AppStateFacade::autoMountDeviceIdsJsonChanged);
    }
    if (m_settingsController == nullptr) {
        connect(
            m_navigation,
            &NavigationController::listingOptionsChanged,
            this,
            [this]() {
                emit sortFieldChanged();
                emit sortAscChanged();
                emit showHiddenChanged();
                emit foldersFirstChanged();
            });
    }
    connect(m_navigation, &NavigationController::listingOptionsChanged,
            this, &AppStateFacade::previewsEnabledChanged);
    if (m_sidebarFavorites != nullptr) {
        connect(m_sidebarFavorites, &SidebarFavoritesController::favoritesJsonChanged, this, &AppStateFacade::sidebarFavoritesJsonChanged);
        connect(m_sidebarFavorites, &SidebarFavoritesController::hiddenDefaultFavoritesJsonChanged, this, &AppStateFacade::sidebarHiddenDefaultFavoritesJsonChanged);
        connect(m_sidebarFavorites, &SidebarFavoritesController::favoritesChanged, this, &AppStateFacade::sidebarFavoritesChanged);
    } else if (m_settingsController != nullptr) {
        connect(m_settingsController, &ExplorerSettingsController::sidebarFavoritesJsonChanged, this, &AppStateFacade::sidebarFavoritesJsonChanged);
        connect(m_settingsController, &ExplorerSettingsController::sidebarHiddenDefaultFavoritesJsonChanged, this, &AppStateFacade::sidebarHiddenDefaultFavoritesJsonChanged);
        connect(m_settingsController, &ExplorerSettingsController::sidebarFavoritesJsonChanged, this, &AppStateFacade::sidebarFavoritesChanged);
        connect(m_settingsController, &ExplorerSettingsController::sidebarHiddenDefaultFavoritesJsonChanged, this, &AppStateFacade::sidebarFavoritesChanged);
    }
    if (m_archive != nullptr) {
        connect(m_archive, &ArchiveController::stateChanged, this, &AppStateFacade::archiveStateChanged);
        connect(m_archive, &ArchiveController::capabilitiesChanged, this, &AppStateFacade::archiveCapabilitiesChanged);
        connect(
            m_archive,
            &ArchiveController::extractedPathReady,
            this,
            [this](const QString &path) { m_selection->selectPathWhenAvailable(path); });
        connect(m_navigation, &NavigationController::currentPathChanged, this, [this]() {
            m_selection->discardPendingSelectOutside(m_navigation->currentPath());
        });
        connect(
            m_archive,
            &ArchiveController::operationFinished,
            this,
            &AppStateFacade::filesystemActionFinished);
    }

    connect(
        m_navigation,
        &NavigationController::currentPathChanged,
        this,
        &AppStateFacade::currentPathChanged);
    connect(
        m_navigation,
        &NavigationController::historyChanged,
        this,
        &AppStateFacade::historyChanged);
    connect(
        m_navigation,
        &NavigationController::tabsChanged,
        this,
        &AppStateFacade::tabsChanged);
    connect(
        m_navigation,
        &NavigationController::activeTabIndexChanged,
        this,
        &AppStateFacade::activeTabIndexChanged);
    connect(
        m_navigation,
        &NavigationController::loadingChanged,
        this,
        &AppStateFacade::loadingDirChanged);
    connect(
        m_navigation,
        &NavigationController::initialContentReadyChanged,
        this,
        &AppStateFacade::initialContentReadyChanged);
    connect(
        m_navigation,
        &NavigationController::loadErrorChanged,
        this,
        &AppStateFacade::loadErrorChanged);
    connect(
        m_navigation,
        &NavigationController::remoteStateChanged,
        this,
        &AppStateFacade::remoteDirectoryActiveChanged);
    connect(
        m_navigation,
        &NavigationController::searchStateChanged,
        this,
        &AppStateFacade::searchStateChanged);
    connect(
        m_selection,
        &SelectionController::selectedFileChanged,
        this,
        &AppStateFacade::selectedFileChanged);
    connect(
        m_selection,
        &SelectionController::selectedFilesChanged,
        this,
        &AppStateFacade::selectedFilesChanged);
    connect(
        m_selection,
        &SelectionController::selectedPathsChanged,
        this,
        &AppStateFacade::selectedPathsChanged);
    connect(
        m_selection,
        &SelectionController::lastSelectedIndexChanged,
        this,
        &AppStateFacade::lastSelectedIndexChanged);
    connect(
        m_model,
        &QAbstractItemModel::modelReset,
        this,
        &AppStateFacade::handleModelChanged);
    connect(
        m_model,
        &DirectoryModel::contentChanged,
        this,
        &AppStateFacade::handleModelChanged);
    connect(
        m_model,
        &QAbstractItemModel::rowsRemoved,
        this,
        [this]() { handleModelChanged(); });

    connect(
        m_selection,
        &SelectionController::selectedPathsChanged,
        this,
        [this]() {
            if (m_fileOperations != nullptr) {
                m_fileOperations->setSelection(selectedPathsInCurrentFolder());
            }
        });

    if (m_fileOperations != nullptr) {
        connect(
            m_fileOperations,
            &FileOperationsController::clipboardChanged,
            this,
            &AppStateFacade::clipboardStateChanged);
        connect(
            m_fileOperations,
            &FileOperationsController::operationStateChanged,
            this,
            &AppStateFacade::fileOperationStateChanged);
        connect(
            m_fileOperations,
            &FileOperationsController::pasteConflictChanged,
            this,
            &AppStateFacade::pasteConflictStateChanged);
        connect(
            m_fileOperations,
            &FileOperationsController::imagePasted,
            this,
            [this](const QString &) { m_navigation->refreshCurrentFolder(); });
        connect(
            m_fileOperations,
            &FileOperationsController::operationFinished,
            this,
            [this](const FileOperationResult &result) {
                if (result.ok) {
                    m_navigation->refreshCurrentFolder();
                }
            });
    }
    if (m_devices != nullptr) {
        connect(
            m_devices,
            &DeviceController::devicesChanged,
            this,
            &AppStateFacade::deviceStateChanged);
        connect(
            m_devices,
            &DeviceController::errorChanged,
            this,
            &AppStateFacade::deviceStateChanged);
        connect(
            m_devices,
            &DeviceController::autoMountChanged,
            this,
            [this]() {
                emit deviceStateChanged();
            });
    }
    if (m_filesystemService != nullptr) {
        connect(
            m_filesystemService,
            &Services::FilesystemService::operationFinished,
            this,
            [this](const UtilityResult &result) {
                const auto operation = result.operation.toUtf8();
                if (explorer_facade_actions_complete_install(m_actions.get(), ProtocolBridge::bytes(operation))) {
                    emit archiveStateChanged();
                }
                const auto network = explorer_network_complete(
                    &m_networkRequests, result.requestId, ProtocolBridge::bytes(operation),
                    result.ok, result.data.value(QStringLiteral("mountCount")).toDouble());
                const QPointer<AppStateFacade> self(this);
                if (network == EXPLORER_NETWORK_SHOW_DIALOG) {
                    emit networkConnectRequested();
                } else if (network == EXPLORER_NETWORK_CONNECTED || network == EXPLORER_NETWORK_FAILED) {
                    emit networkMountFinished(result.ok, result.errorMessage);
                }
                if (!self)
                    return;
                if (network == EXPLORER_NETWORK_BROWSE || network == EXPLORER_NETWORK_CONNECTED)
                    emit networkBrowseRequested();
                if (!self)
                    return;
                const auto effect = explorer_facade_trash_completion(
                    reinterpret_cast<const uint8_t *>(operation.constData()), size_t(operation.size()));
                if (effect != EXPLORER_TRASH_IGNORE) {
                    m_navigation->refreshCurrentFolder();
                    if (effect == EXPLORER_TRASH_REFRESH_SELECTION) {
                        QStringList completedPaths;
                        const QJsonArray items = result.data.value(QStringLiteral("items")).toArray();
                        QStringList paths, statuses;
                        paths.reserve(items.size());
                        statuses.reserve(items.size());
                        for (const QJsonValue &value : items) {
                            const QJsonObject item = value.toObject();
                            statuses.append(item.value(QStringLiteral("status")).toString());
                            paths.append(item.value(QStringLiteral("path")).toString());
                        }
                        std::vector<ExplorerFacadeTrashItem> entries;
                        entries.reserve(size_t(paths.size()));
                        for (qsizetype index = 0; index < paths.size(); ++index)
                            entries.push_back({nativeString(statuses.at(index)), nativeString(paths.at(index))});
                        std::vector<size_t> selected(entries.size());
                        bool clear = false;
                        const auto count = explorer_facade_trash_selection(
                            entries.data(), entries.size(), result.ok, selected.data(), &clear);
                        if (count == std::numeric_limits<size_t>::max())
                            qFatal("Invalid trash completion input");
                        for (size_t index = 0; index < count; ++index)
                            completedPaths.append(paths.at(qsizetype(selected[index])));
                        if (clear) {
                            m_selection->clearSelection();
                        } else {
                            m_selection->removePaths(completedPaths);
                        }
                    }
                }
                emit filesystemActionFinished(
                    result.requestId,
                    result.operation,
                    result.ok,
                    result.data.toVariantMap(),
                    result.ok ? QString() : result.errorMessage);
            });
    }
    if (m_directoryMetricsService != nullptr) {
        connect(
            m_directoryMetricsService,
            &Services::DirectoryMetricsService::progress,
            this,
            [this](BackendRequestId requestId, const DirectoryMetricsProgress &progress) {
                if (!explorer_facade_metrics_update(m_metrics.get(), requestId, false,
                                                   nativeString(progress.state), metricsCounts(progress), {})) {
                    return;
                }
                emit directoryMetricsStateChanged();
                emit directoryMetricsUpdated(requestId);
            },
            Qt::QueuedConnection);
        connect(
            m_directoryMetricsService,
            &Services::DirectoryMetricsService::finished,
            this,
            [this](BackendRequestId requestId, const DirectoryMetricsResult &result) {
                if (!explorer_facade_metrics_update(m_metrics.get(), requestId, true,
                                                   nativeString(result.state), metricsCounts(result),
                                                   nativeString(result.errorMessage))) {
                    return;
                }
                emit directoryMetricsStateChanged();
                emit directoryMetricsUpdated(requestId);
            },
            Qt::QueuedConnection);
        connect(
            m_directoryMetricsService,
            &Services::DirectoryMetricsService::failed,
            this,
            [this](const BackendError &error) {
                if (!explorer_facade_metrics_failed(m_metrics.get(), error.requestId, nativeString(error.message))) {
                    return;
                }
                emit directoryMetricsStateChanged();
                emit directoryMetricsUpdated(error.requestId);
            },
            Qt::QueuedConnection);
        connect(
            m_directoryMetricsService,
            &Services::DirectoryMetricsService::superseded,
            this,
            [this](BackendRequestId requestId) {
                emit directoryMetricsSuperseded(requestId);
            },
            Qt::QueuedConnection);
    }
    if (m_openWith != nullptr) {
        connect(
            m_openWith,
            &OpenWithController::applicationsChanged,
            this,
            [this]() {
                const QString path = qtString(explorer_facade_ui_state_open_with_path(m_uiState.get()));
                if (!path.isEmpty()) {
                    emit openWithReady(path, m_openWith->applicationList());
                }
            });
        connect(
            m_openWith,
            &OpenWithController::errorChanged,
            this,
            [this]() {
                const QString path = qtString(explorer_facade_ui_state_open_with_path(m_uiState.get()));
                if (!path.isEmpty() && !m_openWith->error().isEmpty()) {
                    emit openWithReady(path, {});
                }
            });
    }
    if (m_wallpaperService != nullptr) {
        connect(
            m_wallpaperService,
            &Services::WallpaperService::finished,
            this,
            [this](quint64, bool ok, const QString &error) {
                explorer_facade_actions_complete_wallpaper(m_actions.get());
                emit wallpaperStateChanged();
                emit filesystemActionFinished(0, QStringLiteral("wallpaper"), ok, {}, error);
            });
    }
}

AppStateFacade::AppStateFacade(
    NavigationController *navigation,
    SelectionController *selection,
    DirectoryModel *model,
    QObject *parent)
    : AppStateFacade(AppStateFacadeDependencies {navigation, selection, model}, parent)
{
}

QAbstractItemModel *AppStateFacade::fileModel() const
{
    return m_model;
}

QAbstractItemModel *AppStateFacade::sidebarFavoritesModel() const
{
    return m_sidebarFavorites == nullptr ? nullptr : m_sidebarFavorites->model();
}

QString AppStateFacade::homePath() const
{
    return QDir::homePath();
}

QString AppStateFacade::runtimeRoot() const
{
    return m_runtimePaths.root.isEmpty()
        ? qEnvironmentVariable("ASTREA_ROOT")
        : m_runtimePaths.root;
}

QString AppStateFacade::backendPath() const
{
    if (!m_runtimePaths.backendProgram.isEmpty()) {
        return m_runtimePaths.backendProgram;
    }
    return runtimeRoot().isEmpty()
        ? QString()
        : QDir(runtimeRoot()).filePath(QStringLiteral("Core/bridge/apps/explorer_backend"));
}

QString AppStateFacade::helperPath() const
{
    return {};
}

QString AppStateFacade::wallpaperManagerPath() const
{
    return {};
}

QString AppStateFacade::astreaLaunch() const
{
    if (!m_runtimePaths.launcherProgram.isEmpty()) {
        return m_runtimePaths.launcherProgram;
    }
    return runtimeRoot().isEmpty()
        ? QString()
        : QDir(runtimeRoot()).filePath(QStringLiteral("bin/astrea-launch"));
}

bool AppStateFacade::windowsLaunchRunning() const
{
    return m_windowsLaunchController != nullptr && m_windowsLaunchController->running();
}

QString AppStateFacade::windowsLaunchStatus() const
{
    return m_windowsLaunchController == nullptr ? QString() : m_windowsLaunchController->status();
}

QString AppStateFacade::windowsLaunchError() const
{
    return m_windowsLaunchController == nullptr ? QString() : m_windowsLaunchController->error();
}

QString AppStateFacade::windowsLaunchRunner() const
{
    return m_windowsLaunchController == nullptr ? QString() : m_windowsLaunchController->runner();
}

QString AppStateFacade::windowsLaunchMachine() const
{
    return m_windowsLaunchController == nullptr ? QString() : m_windowsLaunchController->machine();
}

QStringList AppStateFacade::windowsLaunchWarnings() const
{
    return m_windowsLaunchController == nullptr ? QStringList() : m_windowsLaunchController->warnings();
}

quint64 AppStateFacade::directoryMetricsRequestId() const
{
    return explorer_facade_metrics_view(m_metrics.get()).id;
}

bool AppStateFacade::directoryMetricsRunning() const
{
    return explorer_facade_metrics_view(m_metrics.get()).running;
}

QString AppStateFacade::directoryMetricsState() const
{
    return qtString(explorer_facade_metrics_view(m_metrics.get()).state);
}

qint64 AppStateFacade::directoryMetricsBytes() const
{
    return explorer_facade_metrics_view(m_metrics.get()).counts.bytes;
}

qint64 AppStateFacade::directoryMetricsFileCount() const
{
    return explorer_facade_metrics_view(m_metrics.get()).counts.file_count;
}

qint64 AppStateFacade::directoryMetricsDirectoryCount() const
{
    return explorer_facade_metrics_view(m_metrics.get()).counts.directory_count;
}

qint64 AppStateFacade::directoryMetricsUnreadableCount() const
{
    return explorer_facade_metrics_view(m_metrics.get()).counts.unreadable_count;
}

qint64 AppStateFacade::directoryMetricsScannedEntryCount() const
{
    return explorer_facade_metrics_view(m_metrics.get()).counts.scanned_entry_count;
}

QString AppStateFacade::directoryMetricsError() const
{
    return qtString(explorer_facade_metrics_view(m_metrics.get()).error);
}

QString AppStateFacade::networkRootPath() const
{
    return facadePath(0, qEnvironmentVariable("XDG_RUNTIME_DIR"), qEnvironmentVariable("UID"), {}, {});
}

QString AppStateFacade::trashFilesPath() const
{
    return facadePath(1, {}, {}, qEnvironmentVariable("XDG_DATA_HOME"), homePath());
}

QString AppStateFacade::trashInfoPath() const
{
    return facadePath(2, {}, {}, qEnvironmentVariable("XDG_DATA_HOME"), homePath());
}

QString AppStateFacade::trashVirtualPath() const
{
    return QStringLiteral("trash://");
}

QString AppStateFacade::recentVirtualPath() const
{
    return QStringLiteral("recent://");
}

bool AppStateFacade::isPortalDialog() const
{
    return !qEnvironmentVariable("ASTREA_FILE_DIALOG_OPTIONS").isEmpty()
        || !qEnvironmentVariable("BENCH_FILE_DIALOG_OPTIONS").isEmpty();
}

QString AppStateFacade::currentPath() const
{
    return m_navigation->currentPath();
}

QStringList AppStateFacade::history() const
{
    return m_navigation->history();
}

int AppStateFacade::historyIdx() const
{
    return m_navigation->historyIndex();
}

QVariantList AppStateFacade::tabs() const
{
    return m_navigation->tabs();
}

QVariantList AppStateFacade::breadcrumbParts() const
{
    return m_navigation->breadcrumbParts();
}

int AppStateFacade::activeTabIndex() const
{
    return m_navigation->activeTabIndex();
}

bool AppStateFacade::loadingDir() const
{
    return m_navigation->loading();
}

bool AppStateFacade::initialContentReady() const
{
    return m_navigation->initialContentReady();
}

QString AppStateFacade::loadError() const
{
    return m_navigation->loadError();
}

bool AppStateFacade::remoteDirectoryActive() const
{
    return m_navigation->remoteDirectoryActive();
}

bool AppStateFacade::searchActive() const
{
    return m_navigation->searchActive();
}

bool AppStateFacade::searchVisible() const
{
    return m_navigation->searchVisible();
}

QString AppStateFacade::searchQuery() const
{
    return m_navigation->searchQuery();
}

QString AppStateFacade::selectedFile() const
{
    return m_selection->selectedFile();
}

QStringList AppStateFacade::selectedFiles() const
{
    return m_selection->selectedFiles();
}

QStringList AppStateFacade::selectedPaths() const
{
    return m_selection->selectedPaths();
}

int AppStateFacade::lastSelectedIndex() const
{
    return m_selection->lastSelectedIndex();
}

int AppStateFacade::fileModelRevision() const
{
    // Reading the value must not advance it; keep a separate view in Rust.
    return explorer_facade_model_revision_value(m_fileModelRevision.get());
}

bool AppStateFacade::fileModelFilling() const
{
    return m_navigation->loading();
}

bool AppStateFacade::showPreview() const
{
    return m_settingsController == nullptr
        ? explorer_facade_ui_state_show_preview(m_uiState.get())
        : m_settingsController->showPreview();
}

bool AppStateFacade::previewsEnabled() const
{
    return m_navigation->previews();
}

QString AppStateFacade::viewMode() const
{
    return m_settingsController == nullptr ? QStringLiteral("list") : m_settingsController->viewMode();
}

QString AppStateFacade::sortField() const
{
    return m_navigation->sortField();
}

bool AppStateFacade::sortAsc() const
{
    return m_navigation->sortAscending();
}

bool AppStateFacade::showHidden() const
{
    return m_navigation->showHidden();
}

bool AppStateFacade::foldersFirst() const
{
    return m_navigation->foldersFirst();
}

bool AppStateFacade::groupingEnabled() const
{
    return m_settingsController == nullptr ? true : m_settingsController->groupingEnabled();
}

double AppStateFacade::zoomLevel() const
{
    return m_settingsController == nullptr ? 1.0 : m_settingsController->zoomLevel();
}

QString AppStateFacade::autoMountDeviceIdsJson() const
{
    if (m_devices != nullptr) {
        return m_devices->autoMountDeviceIdsJson();
    }
    return m_settingsController == nullptr ? QStringLiteral("[]") : m_settingsController->autoMountDeviceIdsJson();
}

QString AppStateFacade::sidebarFavoritesJson() const
{
    return m_settingsController == nullptr ? QStringLiteral("[]") : m_settingsController->sidebarFavoritesJson();
}

QString AppStateFacade::sidebarHiddenDefaultFavoritesJson() const
{
    return m_settingsController == nullptr
        ? QStringLiteral("[]")
        : m_settingsController->sidebarHiddenDefaultFavoritesJson();
}

QVariantList AppStateFacade::sidebarFavorites() const
{
    return m_sidebarFavorites == nullptr ? QVariantList() : m_sidebarFavorites->favorites();
}

QVariantList AppStateFacade::sidebarHiddenDefaultFavorites() const
{
    return m_sidebarFavorites == nullptr
        ? QVariantList()
        : m_sidebarFavorites->hiddenDefaultFavorites();
}

int AppStateFacade::sidebarFavoritesRevision() const
{
    return m_sidebarFavorites == nullptr ? 0 : m_sidebarFavorites->revision();
}

QStringList AppStateFacade::defaultSidebarFavoritePaths() const
{
    return m_sidebarFavorites == nullptr
        ? QStringList()
        : m_sidebarFavorites->defaultFavoritePaths();
}

bool AppStateFacade::inTrashView() const
{
    return isTrashPath(currentPath());
}

bool AppStateFacade::dialogActive() const
{
    return explorer_facade_dialog_active(m_dialog.get());
}

QString AppStateFacade::dialogMode() const
{
    return qtString(explorer_facade_dialog_mode(m_dialog.get()));
}

QStringList AppStateFacade::dialogFilePatterns() const
{
    QStringList patterns;
    const auto count = explorer_facade_dialog_pattern_count(m_dialog.get());
    patterns.reserve(qsizetype(count));
    for (size_t i = 0; i < count; ++i)
        patterns.append(qtString(explorer_facade_dialog_pattern(m_dialog.get(), i)));
    return patterns;
}

QStringList AppStateFacade::clipboardFiles() const
{
    return m_fileOperations == nullptr ? QStringList() : m_fileOperations->clipboardFiles();
}

QString AppStateFacade::clipboardMode() const
{
    return m_fileOperations == nullptr
        ? QStringLiteral("copy")
        : m_fileOperations->clipboardMode();
}

bool AppStateFacade::fileOperationRunning() const
{
    return m_fileOperations != nullptr && m_fileOperations->running();
}

double AppStateFacade::fileOperationProgress() const
{
    return m_fileOperations == nullptr ? 0.0 : m_fileOperations->operationProgress();
}

int AppStateFacade::fileOperationPercent() const
{
    return m_fileOperations == nullptr ? 0 : m_fileOperations->operationPercent();
}

QString AppStateFacade::fileOperationFileName() const
{
    return m_fileOperations == nullptr ? QString() : m_fileOperations->operationFileName();
}

QString AppStateFacade::fileOperationStatus() const
{
    return m_fileOperations == nullptr ? QString() : m_fileOperations->operationStatus();
}

QString AppStateFacade::fileOperationError() const
{
    return m_fileOperations == nullptr ? QString() : m_fileOperations->operationError();
}

QString AppStateFacade::fileOperationDestination() const
{
    return m_fileOperations == nullptr ? QString() : m_fileOperations->operationDestination();
}

int AppStateFacade::fileOperationDoneCount() const
{
    return m_fileOperations == nullptr ? 0 : m_fileOperations->operationDoneCount();
}

int AppStateFacade::fileOperationTotalCount() const
{
    return m_fileOperations == nullptr ? 0 : m_fileOperations->operationTotalCount();
}

QString AppStateFacade::fileOperationMode() const
{
    return m_fileOperations == nullptr ? QString() : m_fileOperations->operationMode();
}

QString AppStateFacade::fileOperationState() const
{
    return m_fileOperations == nullptr ? QString() : m_fileOperations->operationState();
}

QVariantList AppStateFacade::fileOperationItems() const
{
    return m_fileOperations == nullptr ? QVariantList() : m_fileOperations->operationItems();
}

bool AppStateFacade::pasteConflictVisible() const
{
    return m_fileOperations != nullptr && m_fileOperations->pasteConflictVisible();
}

QVariantList AppStateFacade::pasteConflictItems() const
{
    return m_fileOperations == nullptr ? QVariantList() : m_fileOperations->pasteConflictItems();
}

QString AppStateFacade::pendingPasteRename() const
{
    return m_fileOperations == nullptr ? QString() : m_fileOperations->pendingPasteRename();
}

QVariantList AppStateFacade::deviceModel() const
{
    QVariantList result;
    if (m_devices == nullptr) {
        return result;
    }
    for (const DeviceEntry &device : m_devices->devices()) {
        QVariantMap item;
        item.insert(QStringLiteral("id"), device.id);
        item.insert(QStringLiteral("devicePath"), device.devicePath);
        item.insert(QStringLiteral("title"), device.title);
        item.insert(QStringLiteral("subtitle"), device.subtitle);
        item.insert(QStringLiteral("mountPath"), device.mountPath);
        item.insert(QStringLiteral("desiredMountPath"), device.desiredMountPath);
        item.insert(QStringLiteral("mounted"), device.mounted);
        item.insert(QStringLiteral("canMount"), device.canMount);
        item.insert(QStringLiteral("canUnmount"), device.canUnmount);
        item.insert(QStringLiteral("canRemount"), device.canRemount);
        item.insert(QStringLiteral("removable"), device.removable);
        item.insert(QStringLiteral("icon"), device.icon);
        item.insert(QStringLiteral("autoMount"), m_devices->isAutoMount(device.id));
        result.append(item);
    }
    return result;
}

QString AppStateFacade::deviceError() const
{
    return m_devices == nullptr ? QString() : m_devices->error();
}

QString AppStateFacade::deviceOperationPath() const
{
    return m_devices == nullptr ? QString() : m_devices->operationPath();
}

QString AppStateFacade::deviceOperationType() const
{
    return m_devices == nullptr ? QString() : m_devices->operationType();
}

QString AppStateFacade::deviceOperationTargetMountPath() const
{
    return m_devices == nullptr ? QString() : m_devices->operationTargetMountPath();
}

bool AppStateFacade::deviceOperationOpenAfterMount() const
{
    return m_devices != nullptr && m_devices->operationOpenAfterMount();
}

QString AppStateFacade::lastUnmountedMountPath() const
{
    return m_devices == nullptr ? QString() : m_devices->lastUnmountedMountPath();
}

bool AppStateFacade::archiveExtractionRunning() const
{
    return m_archive != nullptr && m_archive->running();
}
double AppStateFacade::archiveExtractionProgress() const
{
    return m_archive == nullptr ? 0.0 : m_archive->progress();
}
int AppStateFacade::archiveExtractionPercent() const
{
    return m_archive == nullptr ? 0 : m_archive->percent();
}
QString AppStateFacade::archiveExtractionFileName() const
{
    return m_archive == nullptr ? QString() : m_archive->fileName();
}
QString AppStateFacade::archiveExtractionStatus() const
{
    return m_archive == nullptr ? QString() : m_archive->status();
}
QString AppStateFacade::archiveExtractionError() const
{
    return m_archive == nullptr ? QString() : m_archive->error();
}
QString AppStateFacade::archiveExtractionDestination() const
{
    return m_archive == nullptr ? QString() : m_archive->destination();
}
int AppStateFacade::archiveExtractionDoneCount() const
{
    return m_archive == nullptr ? 0 : m_archive->doneCount();
}
int AppStateFacade::archiveExtractionTotalCount() const
{
    return m_archive == nullptr ? 0 : m_archive->totalCount();
}
QString AppStateFacade::archiveExtractionRemainingText() const
{
    return m_archive == nullptr ? QString() : m_archive->remainingText();
}
QString AppStateFacade::archiveOperationKind() const
{
    return m_archive == nullptr ? QString() : m_archive->operationKind();
}
QString AppStateFacade::archiveWorkflowState() const
{
    return m_archive == nullptr ? QStringLiteral("idle") : m_archive->workflowState();
}
QString AppStateFacade::archivePhase() const
{
    return m_archive == nullptr ? QString() : m_archive->phase();
}
QString AppStateFacade::archiveCurrentPath() const
{
    return m_archive == nullptr ? QString() : m_archive->currentPath();
}
QString AppStateFacade::archiveCurrentName() const
{
    return m_archive == nullptr ? QString() : m_archive->currentName();
}
qint64 AppStateFacade::archiveBytesDone() const
{
    return m_archive == nullptr ? -1 : m_archive->bytesDone();
}
qint64 AppStateFacade::archiveBytesTotal() const
{
    return m_archive == nullptr ? -1 : m_archive->bytesTotal();
}
QVariantList AppStateFacade::archiveCapabilities() const
{
    return m_archive == nullptr ? QVariantList{} : m_archive->capabilities();
}
bool AppStateFacade::archivePasswordPromptVisible() const
{
    return m_archive != nullptr && m_archive->passwordPromptVisible();
}
QString AppStateFacade::archivePasswordError() const
{
    return m_archive == nullptr ? QString() : m_archive->passwordError();
}
bool AppStateFacade::archiveConflictVisible() const
{
    return m_archive != nullptr && m_archive->conflictVisible();
}
QString AppStateFacade::archiveConflictDestination() const
{
    return m_archive == nullptr ? QString() : m_archive->conflictDestination();
}
QString AppStateFacade::archiveConflictName() const
{
    return m_archive == nullptr ? QString() : m_archive->conflictName();
}
bool AppStateFacade::appImageInstallRunning() const {
    return explorer_facade_actions_running(m_actions.get(), EXPLORER_FACADE_APPIMAGE);
}
bool AppStateFacade::wallpaperApplyRunning() const {
    return explorer_facade_actions_running(m_actions.get(), EXPLORER_FACADE_WALLPAPER);
}

void AppStateFacade::setShowPreview(bool showPreviewValue)
{
    if (m_settingsController != nullptr) {
        m_settingsController->setShowPreview(showPreviewValue);
        return;
    }
    if (!explorer_facade_ui_state_set_show_preview(m_uiState.get(), showPreviewValue)) {
        return;
    }
    emit showPreviewChanged();
}

QString AppStateFacade::thumbnailPreparationMode() const
{
    return m_thumbnailPreparation ? m_thumbnailPreparation->folderMode(currentPath()) : QStringLiteral("automatic");
}

void AppStateFacade::setThumbnailPreparationMode(const QString &mode)
{
    if (m_thumbnailPreparation) m_thumbnailPreparation->setFolderMode(currentPath(), mode);
}

void AppStateFacade::setPreviewsEnabled(bool enabled)
{
    if (m_previewController != nullptr) {
        m_previewController->setEnabled(enabled);
    }
    m_navigation->setPreviews(enabled);
}

void AppStateFacade::setViewMode(const QString &viewModeValue)
{
    if (m_settingsController == nullptr) {
        return;
    }
    m_settingsController->setViewMode(viewModeValue);
}

void AppStateFacade::setSortField(const QString &sortFieldValue)
{
    if (m_settingsController != nullptr) {
        m_settingsController->setSortField(sortFieldValue);
        return;
    }
    m_navigation->setSortField(sortFieldValue);
}

void AppStateFacade::setSortAsc(bool sortAscendingValue)
{
    if (m_settingsController != nullptr) {
        m_settingsController->setSortAscending(sortAscendingValue);
        return;
    }
    m_navigation->setSortAscending(sortAscendingValue);
}

void AppStateFacade::setShowHidden(bool showHiddenValue)
{
    if (m_settingsController != nullptr) {
        m_settingsController->setShowHidden(showHiddenValue);
        return;
    }
    m_navigation->setShowHidden(showHiddenValue);
}

void AppStateFacade::setFoldersFirst(bool foldersFirstValue)
{
    if (m_settingsController != nullptr) {
        m_settingsController->setFoldersFirst(foldersFirstValue);
        return;
    }
    m_navigation->setFoldersFirst(foldersFirstValue);
}

void AppStateFacade::setGroupingEnabled(bool groupingEnabledValue)
{
    if (m_settingsController == nullptr) {
        return;
    }
    m_settingsController->setGroupingEnabled(groupingEnabledValue);
}

void AppStateFacade::setZoomLevel(double zoomLevelValue)
{
    if (m_settingsController == nullptr) {
        return;
    }
    m_settingsController->setZoomLevel(zoomLevelValue);
}

void AppStateFacade::increaseZoom()
{
    setZoomLevel(explorer_settings_zoom_step(zoomLevel(), EXPLORER_ZOOM_IN));
}

void AppStateFacade::decreaseZoom()
{
    setZoomLevel(explorer_settings_zoom_step(zoomLevel(), EXPLORER_ZOOM_OUT));
}

void AppStateFacade::resetZoom()
{
    setZoomLevel(explorer_settings_zoom_step(zoomLevel(), EXPLORER_ZOOM_RESET));
}

void AppStateFacade::setZoom(double level)
{
    setZoomLevel(level);
}

void AppStateFacade::setAutoMountDeviceIdsJson(const QString &json)
{
    if (m_settingsController != nullptr) {
        m_settingsController->setAutoMountDeviceIdsJson(json);
    } else if (m_devices != nullptr) {
        m_devices->setAutoMountDeviceIdsJson(json);
    }
}

void AppStateFacade::setSidebarFavoritesJson(const QString &json)
{
    if (m_settingsController == nullptr) {
        return;
    }
    m_settingsController->setSidebarFavoritesJson(json);
}

void AppStateFacade::setSidebarHiddenDefaultFavoritesJson(const QString &json)
{
    if (m_settingsController == nullptr) {
        return;
    }
    m_settingsController->setSidebarHiddenDefaultFavoritesJson(json);
}

void AppStateFacade::setDialogActive(bool active)
{
    if (!explorer_facade_dialog_set_active(m_dialog.get(), active)) {
        return;
    }
    emit dialogStateChanged();
}

void AppStateFacade::setDialogMode(const QString &mode)
{
    if (!explorer_facade_dialog_set_mode(m_dialog.get(), nativeString(mode))) {
        return;
    }
    emit dialogStateChanged();
}

void AppStateFacade::setDialogFilePatterns(const QStringList &patterns)
{
    QList<ExplorerDirectoryKey> nativePatterns;
    nativePatterns.reserve(patterns.size());
    for (const auto &pattern : patterns)
        nativePatterns.append(nativeString(pattern));
    if (!explorer_facade_dialog_set_patterns(m_dialog.get(), nativePatterns.constData(), size_t(nativePatterns.size())))
        return;
    emit dialogStateChanged();
}

void AppStateFacade::setSearchQuery(const QString &query)
{
    m_navigation->setSearchQuery(query);
}

void AppStateFacade::setSelectedFile(const QString &name)
{
    if (name == m_selection->selectedFile()) {
        return;
    }
    if (name.isEmpty()) {
        m_selection->clearSelection();
    } else {
        m_selection->selectByName(name);
    }
}

bool AppStateFacade::navigationNeedsCover(const QString &path) const
{
    if (explorer_facade_is_virtual_trash(nativeString(path))) {
        return false;
    }
    return m_navigation->navigationNeedsCover(path);
}

BackendRequestId AppStateFacade::navigateTo(const QString &path)
{
    if (explorer_facade_is_virtual_trash(nativeString(path))) {
        return m_navigation->navigateTo(trashVirtualPath());
    }
    return m_navigation->navigateTo(path);
}

BackendRequestId AppStateFacade::submitSearch(
    const QString &root,
    const QString &query)
{
    return m_navigation->submitSearch(root, query);
}

void AppStateFacade::startSearch()
{
    m_navigation->startSearch();
}

void AppStateFacade::hideSearch()
{
    m_navigation->hideSearch();
}

void AppStateFacade::clearSearch()
{
    m_navigation->clearSearch();
}

void AppStateFacade::goBack()
{
    m_navigation->goBack();
}

void AppStateFacade::goForward()
{
    m_navigation->goForward();
}

void AppStateFacade::createTab(const QString &path)
{
    m_navigation->createTab(path);
}

void AppStateFacade::closeTab(int index)
{
    m_navigation->closeTab(index);
}

void AppStateFacade::switchTab(int index)
{
    m_navigation->switchTab(index);
}

void AppStateFacade::closeTabById(int tabId)
{
    m_navigation->closeTabById(tabId);
}

void AppStateFacade::switchTabById(int tabId)
{
    m_navigation->switchTabById(tabId);
}

int AppStateFacade::tabIndexById(int tabId) const
{
    return m_navigation->tabIndexById(tabId);
}

void AppStateFacade::moveTab(int fromIndex, int toIndex)
{
    m_navigation->moveTab(fromIndex, toIndex);
}

BackendRequestId AppStateFacade::refreshCurrentFolder()
{
    return m_navigation->refreshCurrentFolder();
}

void AppStateFacade::loadRecent()
{
    if (m_recentController != nullptr) {
        m_recentController->loadAsync();
    }
}

void AppStateFacade::recordRecentAccess(
    const QString &path,
    bool isDirectory,
    const QString &fileUrl)
{
    if (!m_recentController || !explorer_facade_record_recent(!path.isEmpty(), isRecentPath(path),
                                                               isTrashPath(path), dialogActive())) {
        return;
    }

    DirectoryEntry entry;
    if (!m_model->entryForPath(path, &entry)) {
        entry = RecentStore::accessFallback(path, isDirectory, QUrl(fileUrl));
    } else {
        if (entry.fileUrl.isEmpty()) {
            entry.fileUrl = QUrl(fileUrl);
            if (entry.fileUrl.isEmpty()) {
                entry.fileUrl = QUrl::fromLocalFile(path);
            }
        }
        entry.fileIsDir |= isDirectory;
    }
    m_recentController->recordAccess(entry);
}

BackendRequestId AppStateFacade::createFolder(
    const QString &basePath,
    const QString &name)
{
    return m_filesystemService == nullptr
        ? 0
        : m_filesystemService->createFolder(basePath, name);
}

BackendRequestId AppStateFacade::renamePath(
    const QString &sourcePath,
    const QString &newName)
{
    return m_filesystemService == nullptr
        ? 0
        : m_filesystemService->renamePath(sourcePath, newName);
}

BackendRequestId AppStateFacade::requestDirectorySuggestions(
    const QString &basePath,
    const QString &prefix)
{
    return m_filesystemService == nullptr
        ? 0
        : m_filesystemService->suggestDirectories(basePath, prefix);
}

BackendRequestId AppStateFacade::checkExecutable(const QString &program)
{
    return m_filesystemService == nullptr
        ? 0
        : m_filesystemService->checkExecutable(program);
}

BackendRequestId AppStateFacade::requestProperties(const QString &path)
{
    return m_filesystemService == nullptr
        ? 0
        : m_filesystemService->properties(path);
}

BackendRequestId AppStateFacade::requestDirectoryMetrics(const QStringList &paths)
{
    const auto epoch = explorer_facade_metrics_prepare(m_metrics.get(), !paths.isEmpty());
    const QPointer<AppStateFacade> self(this);
    emit directoryMetricsStateChanged();
    if (!self || !explorer_facade_metrics_can_start(m_metrics.get(), epoch))
        return 0;

    const bool serviceAvailable = m_directoryMetricsService != nullptr;
    const auto requestId = serviceAvailable ? m_directoryMetricsService->start(paths) : 0;
    if (!self || !explorer_facade_metrics_started(m_metrics.get(), epoch, requestId, serviceAvailable))
        return 0;
    emit directoryMetricsStateChanged();
    return requestId;
}

void AppStateFacade::cancelDirectoryMetrics(BackendRequestId requestId)
{
    if (m_directoryMetricsService && explorer_facade_metrics_accepts(m_metrics.get(), requestId))
        m_directoryMetricsService->cancel(requestId);
}

BackendRequestId AppStateFacade::createDesktopShortcut(const QString &path)
{
    return m_filesystemService == nullptr
        ? 0
        : m_filesystemService->createDesktopShortcut(path);
}

BackendRequestId AppStateFacade::requestNetworkMountProbe(const QString &rootPath)
{
    const auto epoch = explorer_network_begin_probe(&m_networkRequests);
    const QPointer<AppStateFacade> self(this);
    const auto id = m_filesystemService ? m_filesystemService->networkMountProbe(rootPath) : 0;
    if (self)
        explorer_network_bind_probe(&m_networkRequests, epoch, id);
    return self ? id : 0;
}

void AppStateFacade::deleteSelected()
{
    if (m_filesystemService == nullptr) {
        return;
    }
    const QStringList paths = selectedPathsInCurrentFolder();
    switch (explorer_facade_trash_action(inTrashView(), false, !paths.isEmpty())) {
    case EXPLORER_TRASH_DELETE: {
        QStringList metadataPaths;
        for (const QString &path : paths) {
            DirectoryEntry entry;
            metadataPaths.append(m_model->entryForPath(path, &entry) ? entry.trashInfoPath : QString());
        }
        QList<ExplorerDirectoryKey> metadata;
        metadata.reserve(metadataPaths.size());
        for (const auto &path : std::as_const(metadataPaths))
            metadata.append(nativeString(path));
        const bool hasMetadata = explorer_facade_trash_has_metadata(metadata.constData(), size_t(metadata.size()));
        m_filesystemService->deletePermanently(paths, hasMetadata ? metadataPaths : QStringList());
        break;
    }
    case EXPLORER_TRASH_MOVE:
        m_filesystemService->trash(trashFilesPath(), trashInfoPath(), paths);
        break;
    default:
        break;
    }
}

void AppStateFacade::restoreSelected()
{
    if (!m_filesystemService)
        return;
    const QStringList paths = selectedPathsInCurrentFolder();
    if (explorer_facade_trash_action(inTrashView(), true, !paths.isEmpty()) != EXPLORER_TRASH_RESTORE)
        return;
    for (const QString &path : paths) {
        DirectoryEntry entry;
        const bool hasRow = m_model->entryForPath(path, &entry);
        const QString metadataPath = explorer_facade_restore_metadata(hasRow, !entry.trashInfoPath.isEmpty())
            ? entry.trashInfoPath : trashInfoPath();
        m_filesystemService->restoreTrash(metadataPath, homePath(), {path});
    }
}

void AppStateFacade::emptyTrash()
{
    if (m_filesystemService != nullptr) {
        m_filesystemService->emptyTrash(trashFilesPath(), trashInfoPath());
    }
}

bool AppStateFacade::archiveWorkflowOccupied() const
{
    return m_archive != nullptr && m_archive->workflowOccupied();
}

void AppStateFacade::startArchiveExtraction(const QString &path, const QString &folderName)
{
    if (archiveWorkflowOccupied() || m_archive == nullptr) {
        return;
    }
    m_archive->startArchiveExtraction(path, folderName);
}

QString AppStateFacade::canonicalArchiveStem(const QString &name) const
{
    return ArchiveController::canonicalArchiveStem(name);
}

void AppStateFacade::startArchiveExtractionTo(
    const QString &path,
    const QString &destination)
{
    if (archiveWorkflowOccupied() || m_archive == nullptr) {
        return;
    }
    m_archive->startArchiveExtractionTo(path, destination);
}

void AppStateFacade::startArchiveExtractionAuto(
    const QString &path,
    const QString &destination)
{
    if (archiveWorkflowOccupied() || m_archive == nullptr) {
        return;
    }
    m_archive->startArchiveExtractionAuto(path, destination);
}

void AppStateFacade::startArchiveExtractionHere(
    const QString &path,
    const QString &destination)
{
    if (archiveWorkflowOccupied() || m_archive == nullptr) {
        return;
    }
    m_archive->startArchiveExtractionHere(path, destination);
}

void AppStateFacade::submitArchivePassword(const QString &password)
{
    if (m_archive != nullptr) {
        m_archive->submitArchivePassword(password);
    }
}

void AppStateFacade::cancelArchivePassword()
{
    if (m_archive != nullptr) {
        m_archive->cancelArchivePassword();
    }
}

void AppStateFacade::submitArchiveConflict(const QString &policy)
{
    if (m_archive != nullptr) {
        m_archive->submitArchiveConflict(policy);
    }
}

void AppStateFacade::cancelArchiveConflict()
{
    if (m_archive != nullptr) {
        m_archive->cancelArchiveConflict();
    }
}
void AppStateFacade::cancelArchiveOperation()
{
    if (m_archive != nullptr) {
        m_archive->cancelArchiveOperation();
    }
}
bool AppStateFacade::startArchiveCreation(
    const QStringList &sources,
    const QString &archiveName,
    const QString &format,
    const QString &profile)
{
    if (archiveWorkflowOccupied() || m_archive == nullptr) {
        return false;
    }
    return m_archive->startArchiveCreation(sources, archiveName, format, profile);
}
bool AppStateFacade::canExtractArchive(const QString &path) const
{
    return m_archive != nullptr && m_archive->canExtractArchive(path);
}
bool AppStateFacade::pathExists(const QString &path) const
{
    const auto qtExists = [](void *, ExplorerDirectoryKey value) {
        return QFileInfo::exists(qtString(value));
    };
    return explorer_facade_path_exists(nativeString(path), qtExists, nullptr);
}
void AppStateFacade::startFolderCompression(const QString &path, const QString &format)
{
    if (archiveWorkflowOccupied() || m_archive == nullptr) {
        return;
    }
    m_archive->startFolderCompression(path, format);
}
void AppStateFacade::installAppImage(const QString &path)
{
    if (explorer_facade_actions_start(m_actions.get(), EXPLORER_FACADE_APPIMAGE,
                                      m_filesystemService != nullptr)) {
        emit archiveStateChanged();
        m_filesystemService->installAppImage(path);
    }
}
void AppStateFacade::setAsWallpaper(const QString &path)
{
    if (explorer_facade_actions_start(m_actions.get(), EXPLORER_FACADE_WALLPAPER,
                                      m_wallpaperService != nullptr)) {
        emit wallpaperStateChanged();
        m_wallpaperService->apply(path);
    }
}

QVariantList AppStateFacade::openWithApplications(const QString &path)
{
    if (m_openWith == nullptr) {
        return {};
    }
    explorer_facade_ui_state_set_open_with_path(m_uiState.get(), nativeString(path));
    m_openWith->discover(path);
    return {};
}

bool AppStateFacade::launchOpenWith(const QString &path, const QString &desktopFile)
{
    if (m_openWith == nullptr) {
        return false;
    }
    if (m_launchService == nullptr) {
        return false;
    }
    const OpenWithApplication application = m_openWith->applicationForId(desktopFile);
    if (application.desktopFile.isEmpty()) {
        return false;
    }
    const Services::LaunchResult result = m_launchService->launch(
        m_launchService->desktopLaunch(application.desktopFile, path));
    return result.started;
}

bool AppStateFacade::setDefaultOpenWith(const QString &path, const QString &desktopFile)
{
    if (path.isEmpty() || desktopFile.isEmpty() || m_mimeAppsService == nullptr) {
        return false;
    }
    const QString mime = QMimeDatabase().mimeTypeForFile(path).name();
    if (mime.isEmpty()) {
        return false;
    }
    const OpenWithApplication application = m_openWith == nullptr
        ? OpenWithController::resolveDesktopEntry(desktopFile)
        : m_openWith->applicationForId(desktopFile);
    if (application.id.isEmpty()) {
        return false;
    }
    return m_mimeAppsService->setDefault(mime, application.id);
}

void AppStateFacade::openItem(
    const QString &path,
    bool isDirectory,
    const QString &fileUrl)
{
    Q_UNUSED(fileUrl);
    const auto kind = explorer_launch_item(ProtocolBridge::bytes(path.toCaseFolded().toUtf8()), isDirectory);
    if (kind == EXPLORER_LAUNCH_DIRECTORY) {
        navigateTo(path);
        return;
    }
    if (!m_launchService)
        return;
    switch (kind) {
    case EXPLORER_LAUNCH_DESKTOP:
        m_launchService->launch(m_launchService->desktopLaunch(path));
        break;
    case EXPLORER_LAUNCH_WINDOWS:
        if (m_windowsLaunchController)
            m_windowsLaunchController->launch(m_launchService->windowsLaunch(path));
        break;
    default:
        m_launchService->launch(m_launchService->fileLaunch(path));
        break;
    }
}

void AppStateFacade::openFile(const QString &path)
{
    openItem(path, false, QString());
}

void AppStateFacade::refreshPreviewMetadata()
{
    refreshCurrentFolder();
}

void AppStateFacade::requestVisibleThumbnailRange(
    int firstIndex,
    int lastIndex,
    int physicalTarget)
{
    if (m_previewController == nullptr) {
        return;
    }
    m_previewController->requestVisibleRange(firstIndex, lastIndex, physicalTarget);
}

bool AppStateFacade::isThumbnailCached(const QUrl &previewUrl, int physicalSize) const
{
    return Runtime::ThumbnailImageProvider::contains(previewUrl, QSize(physicalSize, physicalSize));
}

bool AppStateFacade::canLoadThumbnailSynchronously(const QUrl &previewUrl, int physicalSize) const
{
    return Runtime::ThumbnailImageProvider::canLoadSynchronously(previewUrl, QSize(physicalSize, physicalSize));
}

void AppStateFacade::traceStartupMilestone(const QString &milestone) const
{
    Runtime::StartupTrace::mark(milestone);
}

void AppStateFacade::requestSelectedThumbnail(
    const QString &filePath,
    int physicalTarget)
{
    if (m_previewController == nullptr) {
        return;
    }
    m_previewController->requestSelectedPreview(filePath, physicalTarget);
}

void AppStateFacade::requestFileVisualMetadata(int firstIndex, int lastIndex)
{
    if (m_navigation == nullptr) {
        return;
    }
    m_navigation->requestFileVisualMetadata(firstIndex, lastIndex);
}

QString AppStateFacade::themedIconSource(
    const QString &iconName,
    int size,
    const QString &themeName,
    double devicePixelRatio)
{
    Q_UNUSED(themeName);
    if (m_iconThemeService == nullptr) {
        return {};
    }
    return m_iconThemeService->iconSourceForNames({iconName}, size, devicePixelRatio);
}

QString AppStateFacade::sidebarIconSource(
    const QString &iconName,
    int size,
    double devicePixelRatio)
{
    if (m_iconThemeService == nullptr) {
        return {};
    }
    return m_iconThemeService->symbolicIconSourceForNames({iconName}, size, devicePixelRatio);
}

QString AppStateFacade::effectiveIconTheme() const
{
    return m_iconThemeService != nullptr ? m_iconThemeService->effectiveTheme() : QString();
}

quint64 AppStateFacade::iconThemeRevision() const
{
    return m_iconThemeService != nullptr ? m_iconThemeService->revision() : 0;
}

QString AppStateFacade::fileIconName(
    const QString &path,
    bool isDirectory,
    bool isExecutable) const
{
    if (m_iconThemeService == nullptr) {
        return {};
    }
    return m_iconThemeService->iconCandidatesForFile(path, isDirectory, isExecutable).value(0);
}

QString AppStateFacade::fileIconSource(
    const QString &path,
    bool isDirectory,
    bool isExecutable,
    int size,
    const QString &semanticIconName,
    double devicePixelRatio) const
{
    if (m_iconThemeService == nullptr) {
        return {};
    }
    return m_iconThemeService->fileIconSource(
        path,
        isDirectory,
        isExecutable,
        size,
        semanticIconName,
        devicePixelRatio);
}

QString AppStateFacade::richFileIconSource(
    const QString &path,
    bool isDirectory,
    bool isExecutable,
    int size,
    const QString &semanticIconName,
    const QStringList &iconNames,
    const QUrl &iconFileUrl,
    const QString &iconFileVersion,
    double devicePixelRatio) const
{
    if (m_iconThemeService == nullptr) {
        return {};
    }
    return m_iconThemeService->richFileIconSource(
        path,
        isDirectory,
        isExecutable,
        size,
        semanticIconName,
        iconNames,
        iconFileUrl,
        iconFileVersion,
        devicePixelRatio);
}

QString AppStateFacade::emblemIconSource(
    const QString &name,
    int size,
    double devicePixelRatio) const
{
    if (m_iconThemeService == nullptr) {
        return {};
    }
    return m_iconThemeService->emblemIconSource(name, size, devicePixelRatio);
}

bool AppStateFacade::writePortalResult(const QString &json)
{
    const auto primary = qEnvironmentVariable("ASTREA_FILE_DIALOG_RESULT_FILE").toUtf8();
    const auto fallback = qEnvironmentVariable("BENCH_FILE_DIALOG_RESULT_FILE").toUtf8();
    const auto contents = json.toUtf8();
    return explorer_portal_write_result(ProtocolBridge::bytes(primary),
                                        ProtocolBridge::bytes(fallback),
                                        ProtocolBridge::bytes(contents));
}

BackendRequestId AppStateFacade::connectToNetwork(const QString &address)
{
    if (m_filesystemService == nullptr)
        return 0;
    const auto normalized = normalizedNetworkAddress(address);
    if (normalized.isEmpty())
        return 0;
    if (!explorer_network_reserve_mount(&m_networkRequests))
        return 0;
    const QPointer<AppStateFacade> self(this);
    const BackendRequestId requestId = m_filesystemService->networkMount(normalized);
    if (!self)
        return 0;
    explorer_network_bind_mount(&m_networkRequests, requestId);
    return requestId;
}

QString AppStateFacade::normalizedNetworkAddress(const QString &address) const
{
    const auto input = address.toUtf8();
    const auto normalized = explorer_network_address(ProtocolBridge::bytes(input));
    return ProtocolBridge::string(normalized.prefix) + ProtocolBridge::string(normalized.address);
}

void AppStateFacade::refreshDevices()
{
    if (m_devices != nullptr) {
        m_devices->refresh();
    }
}

void AppStateFacade::ensureAutoMountDevices()
{
    // Auto-mount policy is applied by the device controller after a refresh.
    refreshDevices();
}

bool AppStateFacade::replaceFileModel(const QVariantList &items)
{
    return m_navigation->replaceFileModel(items);
}

int AppStateFacade::updateFileModelMetadata(const QVariantList &items)
{
    return m_navigation->updateFileModelMetadata(items);
}

int AppStateFacade::removePathsFromFileModel(const QStringList &paths)
{
    return m_navigation->removePathsFromFileModel(paths);
}

QVariant AppStateFacade::selectedItem() const
{
    const QString selectedName = m_selection->selectedFile();
    struct Rows { const DirectoryModel *model; QString name; } rows{m_model, {}};
    const auto nameAt = [](void *context, int32_t row) {
        auto &rows = *static_cast<Rows *>(context);
        rows.name = rows.model->data(rows.model->index(row, 0), DirectoryModel::FileNameRole).toString();
        return nativeString(rows.name);
    };
    const auto row = explorer_facade_selected_item_index(
        nativeString(selectedName), m_model->rowCount(), nameAt, &rows);
    if (row < 0)
        return {};
    const QModelIndex index = m_model->index(row, 0);
    QVariantMap item;
    const auto roles = m_model->roleNames();
    for (auto role = roles.cbegin(); role != roles.cend(); ++role)
        item.insert(QString::fromUtf8(role.value()), m_model->data(index, role.key()));
    return item;
}

QString AppStateFacade::fileUrlForPath(const QString &path) const
{
    const QUrl url(path);
    return url.scheme().isEmpty()
        ? QString::fromUtf8(QUrl::fromLocalFile(path).toEncoded(QUrl::FullyEncoded))
        : path;
}

QString AppStateFacade::joinPath(
    const QString &directory,
    const QString &fileName) const
{
    const auto base = nativeString(directory);
    const auto name = nativeString(fileName);
    const size_t length = explorer_facade_join_path(base, name, nullptr, 0);
    if (length == std::numeric_limits<size_t>::max())
        return {};
    QString path(qsizetype(length), Qt::Uninitialized);
    if (explorer_facade_join_path(base, name, reinterpret_cast<uint16_t *>(path.data()), length) != length)
        return {};
    return path;
}

QStringList AppStateFacade::selectedPathsInCurrentFolder() const
{
    return m_selection->selectedPaths();
}

QString AppStateFacade::selectedUriListInCurrentFolder() const
{
    return QString::fromUtf8(Services::fileUriListData(selectedPathsInCurrentFolder()));
}

bool AppStateFacade::fileMatchesDialogFilter(
    const QString &fileName,
    bool isDirectory) const
{
    return explorer_facade_dialog_state_matches(m_dialog.get(), isDirectory, nativeString(fileName));
}

void AppStateFacade::dropFilePaths(
    const QStringList &paths,
    const QString &destination,
    const QString &mode)
{
    if (m_fileOperations == nullptr || paths.isEmpty() || destination.isEmpty()) {
        return;
    }
    m_fileOperations->transferFiles(paths, destination, mode);
}

void AppStateFacade::dropFiles(
    const QVariantList &urls,
    const QString &destination,
    const QString &mode)
{
    QStringList paths;
    for (const QVariant &value : urls) {
        const QUrl url = value.canConvert<QUrl>()
            ? value.toUrl()
            : QUrl(value.toString());
        const auto text = value.toString();
        switch (explorer_facade_drop_path(url.isLocalFile(), url.scheme().isEmpty(), !text.isEmpty())) {
        case EXPLORER_DROP_LOCAL: paths.append(url.toLocalFile()); break;
        case EXPLORER_DROP_TEXT: paths.append(text); break;
        default: break;
        }
    }
    dropFilePaths(paths, destination, mode);
}

void AppStateFacade::copySelected()
{
    if (m_fileOperations == nullptr) {
        return;
    }
    m_fileOperations->setSelection(selectedPathsInCurrentFolder());
    m_fileOperations->copySelection();
}

void AppStateFacade::cutSelected()
{
    if (m_fileOperations == nullptr) {
        return;
    }
    m_fileOperations->setSelection(selectedPathsInCurrentFolder());
    m_fileOperations->cutSelection();
}

BackendRequestId AppStateFacade::pasteFiles()
{
    if (m_fileOperations == nullptr) {
        return 0;
    }
    return m_fileOperations->pasteFiles(m_navigation->currentPath());
}

bool AppStateFacade::isCutPending(const QString &name) const
{
    return m_fileOperations != nullptr && m_fileOperations->isCutPending(name);
}

bool AppStateFacade::isCutPathPending(const QString &path) const
{
    return m_fileOperations != nullptr && m_fileOperations->isCutPathPending(path);
}

void AppStateFacade::resolvePasteConflict(const QString &policy)
{
    if (m_fileOperations != nullptr) {
        m_fileOperations->resolvePasteConflict(policy);
    }
}

void AppStateFacade::renamePasteConflict(const QString &name)
{
    if (m_fileOperations != nullptr) {
        m_fileOperations->renamePasteConflict(name);
    }
}

void AppStateFacade::cancelPasteConflict()
{
    if (m_fileOperations != nullptr) {
        m_fileOperations->cancelPasteConflict();
    }
}

void AppStateFacade::setPendingPasteRename(const QString &name)
{
    if (m_fileOperations != nullptr) {
        m_fileOperations->setPendingPasteRename(name);
    }
}

BackendRequestId AppStateFacade::requestMountDevice(
    const QString &devicePath,
    bool fromAutoMount,
    bool openAfterMount)
{
    return m_devices == nullptr
        ? 0
        : m_devices->requestMount(devicePath, fromAutoMount, openAfterMount);
}

BackendRequestId AppStateFacade::requestUnmountDevice(
    const QString &devicePath,
    const QString &mountPath)
{
    return m_devices == nullptr ? 0 : m_devices->requestUnmount(devicePath, mountPath);
}

BackendRequestId AppStateFacade::requestRemountDevice(
    const QString &devicePath,
    const QString &mountPath,
    bool openAfterMount)
{
    return m_devices == nullptr
        ? 0
        : m_devices->requestRemount(devicePath, mountPath, openAfterMount);
}

void AppStateFacade::toggleDeviceAutoMount(const QString &deviceId, bool enabled)
{
    if (m_devices != nullptr) {
        m_devices->setAutoMount(deviceId, enabled);
    }
}

bool AppStateFacade::isRecentPath(const QString &path) const
{
    return path == recentVirtualPath();
}

bool AppStateFacade::isTrashPath(const QString &path) const
{
    const auto files = trashFilesPath();
    return explorer_facade_is_trash(nativeString(path), nativeString(files));
}

bool AppStateFacade::canPinSidebarFavorite(const QString &path) const
{
    return m_sidebarFavorites != nullptr && m_sidebarFavorites->canPin(path);
}

bool AppStateFacade::isSidebarFavorite(const QString &path) const
{
    return m_sidebarFavorites != nullptr && m_sidebarFavorites->isFavorite(path);
}

QVariantList AppStateFacade::visibleDefaultSidebarFavorites(
    const QVariantList &items) const
{
    return m_sidebarFavorites == nullptr
        ? QVariantList()
        : m_sidebarFavorites->visibleDefaults(items);
}

void AppStateFacade::pinSidebarFavorite(
    const QString &path,
    const QString &label,
    const QString &icon)
{
    if (m_sidebarFavorites != nullptr) {
        m_sidebarFavorites->pin(path, label, icon);
    }
}

void AppStateFacade::removeSidebarFavorite(const QString &path)
{
    if (m_sidebarFavorites != nullptr) {
        m_sidebarFavorites->remove(path);
    }
}

void AppStateFacade::moveSidebarFavorite(const QString &path, int targetIndex)
{
    if (m_sidebarFavorites != nullptr) {
        m_sidebarFavorites->move(path, targetIndex);
    }
}

bool AppStateFacade::beginSidebarFavoriteDrag(const QString &path)
{
    return m_sidebarFavorites != nullptr && m_sidebarFavorites->beginDrag(path);
}

bool AppStateFacade::previewSidebarFavoriteMove(const QString &path, int finalIndex)
{
    return m_sidebarFavorites != nullptr
        && m_sidebarFavorites->previewMove(path, finalIndex);
}

bool AppStateFacade::commitSidebarFavoriteDrag()
{
    return m_sidebarFavorites != nullptr && m_sidebarFavorites->commitDrag();
}

void AppStateFacade::cancelSidebarFavoriteDrag()
{
    if (m_sidebarFavorites != nullptr) {
        m_sidebarFavorites->cancelDrag();
    }
}

void AppStateFacade::announceContextMenuOpening(const QString &owner)
{
    emit contextMenuOpening(owner);
}

bool AppStateFacade::isSelected(const QString &name) const
{
    return m_selection->isSelected(name);
}

bool AppStateFacade::isPathSelected(const QString &path) const
{
    return m_selection->isPathSelected(path);
}

void AppStateFacade::clearSelection()
{
    m_selection->clearSelection();
}

void AppStateFacade::selectAll()
{
    m_selection->selectAll();
}

void AppStateFacade::selectByName(const QString &name)
{
    m_selection->selectByName(name);
}

void AppStateFacade::selectByPath(const QString &path)
{
    m_selection->selectByPath(path);
}

void AppStateFacade::prepareSelectionForDrag(const QString &name, int index)
{
    m_selection->prepareSelectionForDrag(name, index);
}

void AppStateFacade::handleSelection(
    const QString &name,
    int index,
    bool ctrlMode,
    bool shiftMode,
    bool preserveCurrentSelection)
{
    m_selection->handleSelection(
        name,
        index,
        ctrlMode,
        shiftMode,
        preserveCurrentSelection);
}

void AppStateFacade::handleModelChanged()
{
    explorer_facade_model_revision_advance(m_fileModelRevision.get());
    emit fileModelRevisionChanged();
}

} // namespace Astrea::Explorer::Native::Backend
