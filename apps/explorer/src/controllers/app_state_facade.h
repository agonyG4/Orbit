#pragma once
#include <AstreaSDK/IconThemeService.hpp>

#include <QAbstractItemModel>
#include <QObject>
#include <QUrl>
#include <QVariant>
#include <QVariantList>
#include <QStringList>
#include <memory>

#include "facade_policy_core.h"
#include "filesystem_requests_core.h"

#include "backend/backend_types.h"
#include "runtime/explorer_runtime_paths.h"

namespace Astrea::Explorer::Native::Services {

class FilesystemService;
class DirectoryMetricsService;
using IconThemeService = AstreaSDK::IconThemeService;
class LaunchService;
class MimeAppsService;
class SettingsService;
class WallpaperService;
class WindowsLaunchController;

} // namespace Astrea::Explorer::Native::Services

namespace Astrea::Explorer::Native::Backend {

class ArchiveController;
class DeviceController;
class DirectoryModel;
class ExplorerSettingsController;
class FileOperationsController;
class NavigationController;
class OpenWithController;
class RecentController;
class PreviewController;
class ThumbnailPreparationController;
class SelectionController;
class SidebarFavoritesController;

struct AppStateFacadeDependencies
{
    NavigationController *navigation = nullptr;
    SelectionController *selection = nullptr;
    DirectoryModel *model = nullptr;
    PreviewController *preview = nullptr;
    ThumbnailPreparationController *thumbnailPreparation = nullptr;

    ExplorerSettingsController *settings = nullptr;
    SidebarFavoritesController *sidebarFavorites = nullptr;
    ArchiveController *archive = nullptr;

    FileOperationsController *fileOperations = nullptr;
    DeviceController *devices = nullptr;
    RecentController *recent = nullptr;
    Services::FilesystemService *filesystem = nullptr;
    Services::DirectoryMetricsService *directoryMetrics = nullptr;
    OpenWithController *openWith = nullptr;
    Services::LaunchService *launch = nullptr;
    Services::WindowsLaunchController *windowsLaunch = nullptr;
    Services::WallpaperService *wallpaper = nullptr;
    Services::MimeAppsService *mimeApps = nullptr;
    Services::IconThemeService *iconTheme = nullptr;

    Runtime::ExplorerRuntimePaths runtimePaths;
};

class AppStateFacade final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QAbstractItemModel *fileModel READ fileModel CONSTANT)
    Q_PROPERTY(QAbstractItemModel *sidebarFavoritesModel READ sidebarFavoritesModel CONSTANT)
    Q_PROPERTY(QString homePath READ homePath CONSTANT)
    Q_PROPERTY(QString runtimeRoot READ runtimeRoot CONSTANT)
    Q_PROPERTY(QString backendPath READ backendPath CONSTANT)
    Q_PROPERTY(QString helperPath READ helperPath CONSTANT)
    Q_PROPERTY(QString wallpaperManagerPath READ wallpaperManagerPath CONSTANT)
    Q_PROPERTY(QString astreaLaunch READ astreaLaunch CONSTANT)
    Q_PROPERTY(bool windowsLaunchRunning READ windowsLaunchRunning NOTIFY windowsLaunchStateChanged)
    Q_PROPERTY(QString windowsLaunchStatus READ windowsLaunchStatus NOTIFY windowsLaunchStateChanged)
    Q_PROPERTY(QString windowsLaunchError READ windowsLaunchError NOTIFY windowsLaunchStateChanged)
    Q_PROPERTY(QString windowsLaunchRunner READ windowsLaunchRunner NOTIFY windowsLaunchStateChanged)
    Q_PROPERTY(QString windowsLaunchMachine READ windowsLaunchMachine NOTIFY windowsLaunchStateChanged)
    Q_PROPERTY(QStringList windowsLaunchWarnings READ windowsLaunchWarnings NOTIFY windowsLaunchStateChanged)
    Q_PROPERTY(quint64 directoryMetricsRequestId READ directoryMetricsRequestId NOTIFY directoryMetricsStateChanged)
    Q_PROPERTY(bool directoryMetricsRunning READ directoryMetricsRunning NOTIFY directoryMetricsStateChanged)
    Q_PROPERTY(QString directoryMetricsState READ directoryMetricsState NOTIFY directoryMetricsStateChanged)
    Q_PROPERTY(qint64 directoryMetricsBytes READ directoryMetricsBytes NOTIFY directoryMetricsStateChanged)
    Q_PROPERTY(qint64 directoryMetricsFileCount READ directoryMetricsFileCount NOTIFY directoryMetricsStateChanged)
    Q_PROPERTY(qint64 directoryMetricsDirectoryCount READ directoryMetricsDirectoryCount NOTIFY directoryMetricsStateChanged)
    Q_PROPERTY(qint64 directoryMetricsUnreadableCount READ directoryMetricsUnreadableCount NOTIFY directoryMetricsStateChanged)
    Q_PROPERTY(qint64 directoryMetricsScannedEntryCount READ directoryMetricsScannedEntryCount NOTIFY directoryMetricsStateChanged)
    Q_PROPERTY(QString directoryMetricsError READ directoryMetricsError NOTIFY directoryMetricsStateChanged)
    Q_PROPERTY(QString networkRootPath READ networkRootPath CONSTANT)
    Q_PROPERTY(QString trashFilesPath READ trashFilesPath CONSTANT)
    Q_PROPERTY(QString trashInfoPath READ trashInfoPath CONSTANT)
    Q_PROPERTY(QString trashVirtualPath READ trashVirtualPath CONSTANT)
    Q_PROPERTY(QString recentVirtualPath READ recentVirtualPath CONSTANT)
    Q_PROPERTY(QString effectiveIconTheme READ effectiveIconTheme NOTIFY iconThemeChanged)
    Q_PROPERTY(quint64 iconThemeRevision READ iconThemeRevision NOTIFY iconThemeChanged)
    Q_PROPERTY(bool isPortalDialog READ isPortalDialog CONSTANT)
    Q_PROPERTY(QString currentPath READ currentPath NOTIFY currentPathChanged)
    Q_PROPERTY(QStringList history READ history NOTIFY historyChanged)
    Q_PROPERTY(int historyIdx READ historyIdx NOTIFY historyChanged)
    Q_PROPERTY(QVariantList tabs READ tabs NOTIFY tabsChanged)
    Q_PROPERTY(QVariantList breadcrumbParts READ breadcrumbParts NOTIFY currentPathChanged)
    Q_PROPERTY(int activeTabIndex READ activeTabIndex NOTIFY activeTabIndexChanged)
    Q_PROPERTY(bool loadingDir READ loadingDir NOTIFY loadingDirChanged)
    Q_PROPERTY(bool initialContentReady READ initialContentReady NOTIFY initialContentReadyChanged)
    Q_PROPERTY(QString loadError READ loadError NOTIFY loadErrorChanged)
    Q_PROPERTY(bool remoteDirectoryActive READ remoteDirectoryActive NOTIFY remoteDirectoryActiveChanged)
    Q_PROPERTY(bool searchActive READ searchActive NOTIFY searchStateChanged)
    Q_PROPERTY(bool searchVisible READ searchVisible NOTIFY searchStateChanged)
    Q_PROPERTY(QString searchQuery READ searchQuery WRITE setSearchQuery NOTIFY searchStateChanged)
    Q_PROPERTY(QString selectedFile READ selectedFile WRITE setSelectedFile NOTIFY selectedFileChanged)
    Q_PROPERTY(QStringList selectedFiles READ selectedFiles NOTIFY selectedFilesChanged)
    Q_PROPERTY(QStringList selectedPaths READ selectedPaths NOTIFY selectedPathsChanged)
    Q_PROPERTY(int lastSelectedIndex READ lastSelectedIndex NOTIFY lastSelectedIndexChanged)
    Q_PROPERTY(int fileModelRevision READ fileModelRevision NOTIFY fileModelRevisionChanged)
    Q_PROPERTY(bool fileModelFilling READ fileModelFilling NOTIFY loadingDirChanged)
    Q_PROPERTY(bool showPreview READ showPreview WRITE setShowPreview NOTIFY showPreviewChanged)
    Q_PROPERTY(bool previewsEnabled READ previewsEnabled WRITE setPreviewsEnabled NOTIFY previewsEnabledChanged)
    Q_PROPERTY(QString thumbnailPreparationMode READ thumbnailPreparationMode NOTIFY thumbnailPreparationModeChanged)
    Q_PROPERTY(QString viewMode READ viewMode WRITE setViewMode NOTIFY viewModeChanged)
    Q_PROPERTY(QString sortField READ sortField WRITE setSortField NOTIFY sortFieldChanged)
    Q_PROPERTY(bool sortAsc READ sortAsc WRITE setSortAsc NOTIFY sortAscChanged)
    Q_PROPERTY(bool showHidden READ showHidden WRITE setShowHidden NOTIFY showHiddenChanged)
    Q_PROPERTY(bool foldersFirst READ foldersFirst WRITE setFoldersFirst NOTIFY foldersFirstChanged)
    Q_PROPERTY(bool groupingEnabled READ groupingEnabled WRITE setGroupingEnabled NOTIFY groupingEnabledChanged)
    Q_PROPERTY(double zoomLevel READ zoomLevel WRITE setZoomLevel NOTIFY zoomLevelChanged)
    Q_PROPERTY(QString autoMountDeviceIdsJson READ autoMountDeviceIdsJson WRITE setAutoMountDeviceIdsJson NOTIFY autoMountDeviceIdsJsonChanged)
    Q_PROPERTY(QString sidebarFavoritesJson READ sidebarFavoritesJson WRITE setSidebarFavoritesJson NOTIFY sidebarFavoritesJsonChanged)
    Q_PROPERTY(QString sidebarHiddenDefaultFavoritesJson READ sidebarHiddenDefaultFavoritesJson WRITE setSidebarHiddenDefaultFavoritesJson NOTIFY sidebarHiddenDefaultFavoritesJsonChanged)
    Q_PROPERTY(QVariantList sidebarFavorites READ sidebarFavorites NOTIFY sidebarFavoritesChanged)
    Q_PROPERTY(QVariantList sidebarHiddenDefaultFavorites READ sidebarHiddenDefaultFavorites NOTIFY sidebarFavoritesChanged)
    Q_PROPERTY(int sidebarFavoritesRevision READ sidebarFavoritesRevision NOTIFY sidebarFavoritesChanged)
    Q_PROPERTY(QStringList defaultSidebarFavoritePaths READ defaultSidebarFavoritePaths CONSTANT)
    Q_PROPERTY(bool inTrashView READ inTrashView NOTIFY currentPathChanged)
    Q_PROPERTY(bool dialogActive READ dialogActive WRITE setDialogActive NOTIFY dialogStateChanged)
    Q_PROPERTY(QString dialogMode READ dialogMode WRITE setDialogMode NOTIFY dialogStateChanged)
    Q_PROPERTY(QStringList dialogFilePatterns READ dialogFilePatterns WRITE setDialogFilePatterns NOTIFY dialogStateChanged)
    Q_PROPERTY(QStringList clipboardFiles READ clipboardFiles NOTIFY clipboardStateChanged)
    Q_PROPERTY(QString clipboardMode READ clipboardMode NOTIFY clipboardStateChanged)
    Q_PROPERTY(bool fileOperationRunning READ fileOperationRunning NOTIFY fileOperationStateChanged)
    Q_PROPERTY(double fileOperationProgress READ fileOperationProgress NOTIFY fileOperationStateChanged)
    Q_PROPERTY(int fileOperationPercent READ fileOperationPercent NOTIFY fileOperationStateChanged)
    Q_PROPERTY(QString fileOperationFileName READ fileOperationFileName NOTIFY fileOperationStateChanged)
    Q_PROPERTY(QString fileOperationStatus READ fileOperationStatus NOTIFY fileOperationStateChanged)
    Q_PROPERTY(QString fileOperationError READ fileOperationError NOTIFY fileOperationStateChanged)
    Q_PROPERTY(QString fileOperationDestination READ fileOperationDestination NOTIFY fileOperationStateChanged)
    Q_PROPERTY(int fileOperationDoneCount READ fileOperationDoneCount NOTIFY fileOperationStateChanged)
    Q_PROPERTY(int fileOperationTotalCount READ fileOperationTotalCount NOTIFY fileOperationStateChanged)
    Q_PROPERTY(QString fileOperationMode READ fileOperationMode NOTIFY fileOperationStateChanged)
    Q_PROPERTY(QString fileOperationState READ fileOperationState NOTIFY fileOperationStateChanged)
    Q_PROPERTY(QVariantList fileOperationItems READ fileOperationItems NOTIFY fileOperationStateChanged)
    Q_PROPERTY(bool pasteConflictVisible READ pasteConflictVisible NOTIFY pasteConflictStateChanged)
    Q_PROPERTY(QVariantList pasteConflictItems READ pasteConflictItems NOTIFY pasteConflictStateChanged)
    Q_PROPERTY(QString pendingPasteRename READ pendingPasteRename WRITE setPendingPasteRename NOTIFY pasteConflictStateChanged)
    Q_PROPERTY(QVariantList deviceModel READ deviceModel NOTIFY deviceStateChanged)
    Q_PROPERTY(QString deviceError READ deviceError NOTIFY deviceStateChanged)
    Q_PROPERTY(QString deviceOperationPath READ deviceOperationPath NOTIFY deviceStateChanged)
    Q_PROPERTY(QString deviceOperationType READ deviceOperationType NOTIFY deviceStateChanged)
    Q_PROPERTY(QString deviceOperationTargetMountPath READ deviceOperationTargetMountPath NOTIFY deviceStateChanged)
    Q_PROPERTY(bool deviceOperationOpenAfterMount READ deviceOperationOpenAfterMount NOTIFY deviceStateChanged)
    Q_PROPERTY(QString lastUnmountedMountPath READ lastUnmountedMountPath NOTIFY deviceStateChanged)
    Q_PROPERTY(bool archiveExtractionRunning READ archiveExtractionRunning NOTIFY archiveStateChanged)
    Q_PROPERTY(double archiveExtractionProgress READ archiveExtractionProgress NOTIFY archiveStateChanged)
    Q_PROPERTY(int archiveExtractionPercent READ archiveExtractionPercent NOTIFY archiveStateChanged)
    Q_PROPERTY(QString archiveExtractionFileName READ archiveExtractionFileName NOTIFY archiveStateChanged)
    Q_PROPERTY(QString archiveExtractionStatus READ archiveExtractionStatus NOTIFY archiveStateChanged)
    Q_PROPERTY(QString archiveExtractionError READ archiveExtractionError NOTIFY archiveStateChanged)
    Q_PROPERTY(QString archiveExtractionDestination READ archiveExtractionDestination NOTIFY archiveStateChanged)
    Q_PROPERTY(int archiveExtractionDoneCount READ archiveExtractionDoneCount NOTIFY archiveStateChanged)
    Q_PROPERTY(int archiveExtractionTotalCount READ archiveExtractionTotalCount NOTIFY archiveStateChanged)
    Q_PROPERTY(QString archiveExtractionRemainingText READ archiveExtractionRemainingText NOTIFY archiveStateChanged)
    Q_PROPERTY(QString archiveOperationKind READ archiveOperationKind NOTIFY archiveStateChanged)
    Q_PROPERTY(QString archiveWorkflowState READ archiveWorkflowState NOTIFY archiveStateChanged)
    Q_PROPERTY(QString archivePhase READ archivePhase NOTIFY archiveStateChanged)
    Q_PROPERTY(QString archiveCurrentPath READ archiveCurrentPath NOTIFY archiveStateChanged)
    Q_PROPERTY(QString archiveCurrentName READ archiveCurrentName NOTIFY archiveStateChanged)
    Q_PROPERTY(qint64 archiveBytesDone READ archiveBytesDone NOTIFY archiveStateChanged)
    Q_PROPERTY(qint64 archiveBytesTotal READ archiveBytesTotal NOTIFY archiveStateChanged)
    Q_PROPERTY(QVariantList archiveCapabilities READ archiveCapabilities NOTIFY archiveCapabilitiesChanged)
    Q_PROPERTY(bool archivePasswordPromptVisible READ archivePasswordPromptVisible NOTIFY archiveStateChanged)
    Q_PROPERTY(QString archivePasswordError READ archivePasswordError NOTIFY archiveStateChanged)
    Q_PROPERTY(bool archiveConflictVisible READ archiveConflictVisible NOTIFY archiveStateChanged)
    Q_PROPERTY(QString archiveConflictDestination READ archiveConflictDestination NOTIFY archiveStateChanged)
    Q_PROPERTY(QString archiveConflictName READ archiveConflictName NOTIFY archiveStateChanged)
    Q_PROPERTY(bool archiveWorkflowOccupied READ archiveWorkflowOccupied NOTIFY archiveStateChanged)
    Q_PROPERTY(bool appImageInstallRunning READ appImageInstallRunning NOTIFY archiveStateChanged)
    Q_PROPERTY(bool wallpaperApplyRunning READ wallpaperApplyRunning NOTIFY wallpaperStateChanged)

public:
    explicit AppStateFacade(
        AppStateFacadeDependencies dependencies,
        QObject *parent = nullptr);
    AppStateFacade(
        NavigationController *navigation,
        SelectionController *selection,
        DirectoryModel *model,
        QObject *parent = nullptr);

    QAbstractItemModel *fileModel() const;
    QAbstractItemModel *sidebarFavoritesModel() const;
    QString homePath() const;
    QString runtimeRoot() const;
    QString backendPath() const;
    QString helperPath() const;
    QString wallpaperManagerPath() const;
    QString astreaLaunch() const;
    bool windowsLaunchRunning() const;
    QString windowsLaunchStatus() const;
    QString windowsLaunchError() const;
    QString windowsLaunchRunner() const;
    QString windowsLaunchMachine() const;
    QStringList windowsLaunchWarnings() const;
    quint64 directoryMetricsRequestId() const;
    bool directoryMetricsRunning() const;
    QString directoryMetricsState() const;
    qint64 directoryMetricsBytes() const;
    qint64 directoryMetricsFileCount() const;
    qint64 directoryMetricsDirectoryCount() const;
    qint64 directoryMetricsUnreadableCount() const;
    qint64 directoryMetricsScannedEntryCount() const;
    QString directoryMetricsError() const;
    QString networkRootPath() const;
    QString trashFilesPath() const;
    QString trashInfoPath() const;
    QString trashVirtualPath() const;
    QString recentVirtualPath() const;
    QString effectiveIconTheme() const;
    quint64 iconThemeRevision() const;
    bool isPortalDialog() const;
    QString currentPath() const;
    QStringList history() const;
    int historyIdx() const;
    QVariantList tabs() const;
    QVariantList breadcrumbParts() const;
    int activeTabIndex() const;
    bool loadingDir() const;
    bool initialContentReady() const;
    QString loadError() const;
    bool remoteDirectoryActive() const;
    bool searchActive() const;
    bool searchVisible() const;
    QString searchQuery() const;
    QString selectedFile() const;
    QStringList selectedFiles() const;
    QStringList selectedPaths() const;
    int lastSelectedIndex() const;
    int fileModelRevision() const;
    bool fileModelFilling() const;
    bool showPreview() const;
    bool previewsEnabled() const;
    QString thumbnailPreparationMode() const;
    Q_INVOKABLE void setThumbnailPreparationMode(const QString &mode);
    QString viewMode() const;
    QString sortField() const;
    bool sortAsc() const;
    bool showHidden() const;
    bool foldersFirst() const;
    bool groupingEnabled() const;
    double zoomLevel() const;
    QString autoMountDeviceIdsJson() const;
    QString sidebarFavoritesJson() const;
    QString sidebarHiddenDefaultFavoritesJson() const;
    QVariantList sidebarFavorites() const;
    QVariantList sidebarHiddenDefaultFavorites() const;
    int sidebarFavoritesRevision() const;
    QStringList defaultSidebarFavoritePaths() const;
    bool inTrashView() const;
    bool dialogActive() const;
    QString dialogMode() const;
    QStringList dialogFilePatterns() const;
    QStringList clipboardFiles() const;
    QString clipboardMode() const;
    bool fileOperationRunning() const;
    double fileOperationProgress() const;
    int fileOperationPercent() const;
    QString fileOperationFileName() const;
    QString fileOperationStatus() const;
    QString fileOperationError() const;
    QString fileOperationDestination() const;
    int fileOperationDoneCount() const;
    int fileOperationTotalCount() const;
    QString fileOperationMode() const;
    QString fileOperationState() const;
    QVariantList fileOperationItems() const;
    bool pasteConflictVisible() const;
    QVariantList pasteConflictItems() const;
    QString pendingPasteRename() const;
    QVariantList deviceModel() const;
    QString deviceError() const;
    QString deviceOperationPath() const;
    QString deviceOperationType() const;
    QString deviceOperationTargetMountPath() const;
    bool deviceOperationOpenAfterMount() const;
    QString lastUnmountedMountPath() const;
    bool archiveExtractionRunning() const;
    double archiveExtractionProgress() const;
    int archiveExtractionPercent() const;
    QString archiveExtractionFileName() const;
    QString archiveExtractionStatus() const;
    QString archiveExtractionError() const;
    QString archiveExtractionDestination() const;
    int archiveExtractionDoneCount() const;
    int archiveExtractionTotalCount() const;
    QString archiveExtractionRemainingText() const;
    QString archiveOperationKind() const;
    QString archiveWorkflowState() const;
    QString archivePhase() const;
    QString archiveCurrentPath() const;
    QString archiveCurrentName() const;
    qint64 archiveBytesDone() const;
    qint64 archiveBytesTotal() const;
    QVariantList archiveCapabilities() const;
    bool archivePasswordPromptVisible() const;
    QString archivePasswordError() const;
    bool archiveConflictVisible() const;
    QString archiveConflictDestination() const;
    QString archiveConflictName() const;
    bool appImageInstallRunning() const;
    bool wallpaperApplyRunning() const;

    void setShowPreview(bool showPreview);
    void setPreviewsEnabled(bool enabled);
    void setViewMode(const QString &viewMode);
    void setSortField(const QString &sortField);
    void setSortAsc(bool sortAscending);
    void setShowHidden(bool showHidden);
    void setFoldersFirst(bool foldersFirst);
    void setGroupingEnabled(bool groupingEnabled);
    void setZoomLevel(double zoomLevel);
    void setAutoMountDeviceIdsJson(const QString &json);
    void setSidebarFavoritesJson(const QString &json);
    void setSidebarHiddenDefaultFavoritesJson(const QString &json);
    void setDialogActive(bool active);
    void setDialogMode(const QString &mode);
    void setDialogFilePatterns(const QStringList &patterns);
    void setSearchQuery(const QString &query);
    void setSelectedFile(const QString &name);

    Q_INVOKABLE BackendRequestId navigateTo(const QString &path);
    Q_INVOKABLE bool navigationNeedsCover(const QString &path) const;
    Q_INVOKABLE BackendRequestId submitSearch(
        const QString &root,
        const QString &query = QString());
    Q_INVOKABLE void startSearch();
    Q_INVOKABLE void hideSearch();
    Q_INVOKABLE void clearSearch();
    Q_INVOKABLE void goBack();
    Q_INVOKABLE void goForward();
    Q_INVOKABLE void createTab(const QString &path = QString());
    Q_INVOKABLE void closeTab(int index);
    Q_INVOKABLE void switchTab(int index);
    Q_INVOKABLE void closeTabById(int tabId);
    Q_INVOKABLE void switchTabById(int tabId);
    Q_INVOKABLE int tabIndexById(int tabId) const;
    Q_INVOKABLE void moveTab(int fromIndex, int toIndex);
    Q_INVOKABLE BackendRequestId refreshCurrentFolder();
    Q_INVOKABLE void loadRecent();
    Q_INVOKABLE void recordRecentAccess(
        const QString &path,
        bool isDirectory,
        const QString &fileUrl = QString());
    Q_INVOKABLE BackendRequestId createFolder(
        const QString &basePath,
        const QString &name);
    Q_INVOKABLE BackendRequestId renamePath(
        const QString &sourcePath,
        const QString &newName);
    Q_INVOKABLE BackendRequestId requestDirectorySuggestions(
        const QString &basePath,
        const QString &prefix);
    Q_INVOKABLE BackendRequestId checkExecutable(const QString &program);
    Q_INVOKABLE BackendRequestId requestProperties(const QString &path);
    Q_INVOKABLE BackendRequestId requestDirectoryMetrics(const QStringList &paths);
    Q_INVOKABLE void cancelDirectoryMetrics(BackendRequestId requestId);
    Q_INVOKABLE BackendRequestId createDesktopShortcut(const QString &path);
    Q_INVOKABLE BackendRequestId requestNetworkMountProbe(const QString &rootPath);
    Q_INVOKABLE BackendRequestId connectToNetwork(const QString &address);
    Q_INVOKABLE QString normalizedNetworkAddress(const QString &address) const;
    Q_INVOKABLE void refreshDevices();
    Q_INVOKABLE void ensureAutoMountDevices();
    Q_INVOKABLE bool replaceFileModel(const QVariantList &items);
    Q_INVOKABLE int updateFileModelMetadata(const QVariantList &items);
    Q_INVOKABLE int removePathsFromFileModel(const QStringList &paths);
    Q_INVOKABLE void increaseZoom();
    Q_INVOKABLE void decreaseZoom();
    Q_INVOKABLE void resetZoom();
    Q_INVOKABLE void setZoom(double level);

    Q_INVOKABLE QVariant selectedItem() const;
    Q_INVOKABLE QString fileUrlForPath(const QString &path) const;
    Q_INVOKABLE QString joinPath(
        const QString &directory,
        const QString &fileName) const;

    Q_INVOKABLE QStringList selectedPathsInCurrentFolder() const;
    Q_INVOKABLE QString selectedUriListInCurrentFolder() const;
    Q_INVOKABLE bool fileMatchesDialogFilter(
        const QString &fileName,
        bool isDirectory) const;
    Q_INVOKABLE void dropFilePaths(
        const QStringList &paths,
        const QString &destination,
        const QString &mode = QStringLiteral("copy"));
    Q_INVOKABLE void dropFiles(
        const QVariantList &urls,
        const QString &destination,
        const QString &mode = QStringLiteral("copy"));
    Q_INVOKABLE void copySelected();
    Q_INVOKABLE void cutSelected();
    Q_INVOKABLE BackendRequestId pasteFiles();
    Q_INVOKABLE bool isCutPending(const QString &name) const;
    Q_INVOKABLE bool isCutPathPending(const QString &path) const;
    Q_INVOKABLE void resolvePasteConflict(const QString &policy);
    Q_INVOKABLE void renamePasteConflict(const QString &name);
    Q_INVOKABLE void cancelPasteConflict();
    Q_INVOKABLE void deleteSelected();
    Q_INVOKABLE void restoreSelected();
    Q_INVOKABLE void emptyTrash();
    Q_INVOKABLE void startArchiveExtraction(const QString &path, const QString &folderName);
    Q_INVOKABLE QString canonicalArchiveStem(const QString &name) const;
    Q_INVOKABLE void startArchiveExtractionHere(
        const QString &path,
        const QString &destination);
    Q_INVOKABLE void startArchiveExtractionTo(
        const QString &path,
        const QString &destination);
    Q_INVOKABLE void startArchiveExtractionAuto(
        const QString &path,
        const QString &destination);
    Q_INVOKABLE void submitArchivePassword(const QString &password);
    Q_INVOKABLE void cancelArchivePassword();
    Q_INVOKABLE void submitArchiveConflict(const QString &policy);
    Q_INVOKABLE void cancelArchiveConflict();
    Q_INVOKABLE void cancelArchiveOperation();
    Q_INVOKABLE bool startArchiveCreation(
        const QStringList &sources,
        const QString &archiveName,
        const QString &format,
        const QString &profile);
    Q_INVOKABLE bool canExtractArchive(const QString &path) const;
    Q_INVOKABLE bool pathExists(const QString &path) const;
    Q_INVOKABLE void startFolderCompression(const QString &path, const QString &format);
    Q_INVOKABLE void installAppImage(const QString &path);
    Q_INVOKABLE void setAsWallpaper(const QString &path);
    Q_INVOKABLE QVariantList openWithApplications(const QString &path);
    Q_INVOKABLE bool launchOpenWith(const QString &path, const QString &desktopFile);
    Q_INVOKABLE bool setDefaultOpenWith(const QString &path, const QString &desktopFile);
    Q_INVOKABLE void openItem(const QString &path, bool isDirectory, const QString &fileUrl = QString());
    Q_INVOKABLE void openFile(const QString &path);
    Q_INVOKABLE void refreshPreviewMetadata();
    Q_INVOKABLE void requestVisibleThumbnailRange(
        int firstIndex,
        int lastIndex,
        int physicalTarget);
    Q_INVOKABLE bool isThumbnailCached(const QUrl &previewUrl, int physicalSize) const;
    Q_INVOKABLE bool canLoadThumbnailSynchronously(const QUrl &previewUrl, int physicalSize) const;
    // Startup trace only (ASTREA_EXPLORER_STARTUP_TRACE=1): prints one line per call.
    Q_INVOKABLE void traceStartupMilestone(const QString &milestone) const;
    Q_INVOKABLE void requestSelectedThumbnail(
        const QString &filePath,
        int physicalTarget);
    Q_INVOKABLE void requestFileVisualMetadata(int firstIndex, int lastIndex);
    Q_INVOKABLE QString themedIconSource(
        const QString &iconName,
        int size,
        const QString &themeName,
        double devicePixelRatio = 1.0);
    Q_INVOKABLE QString sidebarIconSource(
        const QString &iconName,
        int size,
        double devicePixelRatio = 1.0);
    Q_INVOKABLE QString fileIconName(
        const QString &path,
        bool isDirectory,
        bool isExecutable) const;
    Q_INVOKABLE QString fileIconSource(
        const QString &path,
        bool isDirectory,
        bool isExecutable,
        int size,
        const QString &semanticIconName = QString(),
        double devicePixelRatio = 1.0) const;
    Q_INVOKABLE QString richFileIconSource(
        const QString &path,
        bool isDirectory,
        bool isExecutable,
        int size,
        const QString &semanticIconName,
        const QStringList &iconNames,
        const QUrl &iconFileUrl,
        const QString &iconFileVersion,
        double devicePixelRatio = 1.0) const;
    Q_INVOKABLE QString emblemIconSource(
        const QString &name,
        int size,
        double devicePixelRatio = 1.0) const;
    Q_INVOKABLE bool writePortalResult(const QString &json);
    Q_INVOKABLE BackendRequestId requestMountDevice(
        const QString &devicePath,
        bool fromAutoMount = false,
        bool openAfterMount = false);
    Q_INVOKABLE BackendRequestId requestUnmountDevice(
        const QString &devicePath,
        const QString &mountPath);
    Q_INVOKABLE BackendRequestId requestRemountDevice(
        const QString &devicePath,
        const QString &mountPath,
        bool openAfterMount = false);
    Q_INVOKABLE void toggleDeviceAutoMount(const QString &deviceId, bool enabled);
    Q_INVOKABLE bool isRecentPath(const QString &path) const;
    Q_INVOKABLE bool isTrashPath(const QString &path) const;
    Q_INVOKABLE bool canPinSidebarFavorite(const QString &path) const;
    Q_INVOKABLE bool isSidebarFavorite(const QString &path) const;
    Q_INVOKABLE QVariantList visibleDefaultSidebarFavorites(
        const QVariantList &items) const;
    Q_INVOKABLE void pinSidebarFavorite(
        const QString &path,
        const QString &label = QString(),
        const QString &icon = QString());
    Q_INVOKABLE void removeSidebarFavorite(const QString &path);
    Q_INVOKABLE void moveSidebarFavorite(const QString &path, int targetIndex);
    Q_INVOKABLE bool beginSidebarFavoriteDrag(const QString &path);
    Q_INVOKABLE bool previewSidebarFavoriteMove(const QString &path, int finalIndex);
    Q_INVOKABLE bool commitSidebarFavoriteDrag();
    Q_INVOKABLE void cancelSidebarFavoriteDrag();
    Q_INVOKABLE void announceContextMenuOpening(const QString &owner);

    void setPendingPasteRename(const QString &name);

    Q_INVOKABLE bool isSelected(const QString &name) const;
    Q_INVOKABLE bool isPathSelected(const QString &path) const;
    Q_INVOKABLE void clearSelection();
    Q_INVOKABLE void selectAll();
    Q_INVOKABLE void selectByName(const QString &name);
    Q_INVOKABLE void selectByPath(const QString &path);
    Q_INVOKABLE void prepareSelectionForDrag(const QString &name, int index);
    Q_INVOKABLE void handleSelection(
        const QString &name,
        int index,
        bool ctrlMode,
        bool shiftMode,
        bool preserveCurrentSelection);

signals:
    void openWithReady(const QString &path, const QVariantList &applications);
    void currentPathChanged();
    void historyChanged();
    void tabsChanged();
    void activeTabIndexChanged();
    void loadingDirChanged();
    void initialContentReadyChanged();
    void loadErrorChanged();
    void remoteDirectoryActiveChanged();
    void searchStateChanged();
    void selectedFileChanged();
    void selectedFilesChanged();
    void selectedPathsChanged();
    void lastSelectedIndexChanged();
    void fileModelRevisionChanged();
    void showPreviewChanged();
    void previewsEnabledChanged();
    void thumbnailPreparationModeChanged();
    void viewModeChanged();
    void sortFieldChanged();
    void sortAscChanged();
    void showHiddenChanged();
    void foldersFirstChanged();
    void groupingEnabledChanged();
    void zoomLevelChanged();
    void autoMountDeviceIdsJsonChanged();
    void sidebarFavoritesJsonChanged();
    void sidebarHiddenDefaultFavoritesJsonChanged();
    void sidebarFavoritesChanged();
    void dialogStateChanged();
    void contextMenuOpening(const QString &owner);
    void clipboardStateChanged();
    void fileOperationStateChanged();
    void pasteConflictStateChanged();
    void deviceStateChanged();
    void archiveStateChanged();
    void archiveCapabilitiesChanged();
    void wallpaperStateChanged();
    void windowsLaunchStateChanged();
    void directoryMetricsStateChanged();
    void directoryMetricsUpdated(
        Astrea::Explorer::Native::Backend::BackendRequestId requestId);
    void directoryMetricsSuperseded(
        Astrea::Explorer::Native::Backend::BackendRequestId requestId);
    void iconThemeChanged();
    void networkConnectRequested();
    void networkBrowseRequested();
    void networkMountFinished(bool ok, const QString &error);
    void filesystemActionFinished(
        Astrea::Explorer::Native::Backend::BackendRequestId requestId,
        const QString &operation,
        bool ok,
        const QVariantMap &data,
        const QString &error);

private slots:
    void handleModelChanged();

private:
    bool archiveWorkflowOccupied() const;

    NavigationController *m_navigation = nullptr;
    SelectionController *m_selection = nullptr;
    DirectoryModel *m_model = nullptr;
    PreviewController *m_previewController = nullptr;
    ThumbnailPreparationController *m_thumbnailPreparation = nullptr;
    ExplorerSettingsController *m_settingsController = nullptr;
    std::unique_ptr<ExplorerFacadeUiState, decltype(&explorer_facade_ui_state_free)> m_uiState{
        explorer_facade_ui_state_new(), &explorer_facade_ui_state_free};
    SidebarFavoritesController *m_sidebarFavorites = nullptr;
    ArchiveController *m_archive = nullptr;
    FileOperationsController *m_fileOperations = nullptr;
    DeviceController *m_devices = nullptr;
    RecentController *m_recentController = nullptr;
    Services::FilesystemService *m_filesystemService = nullptr;
    ExplorerNetworkRequests m_networkRequests {};
    Services::DirectoryMetricsService *m_directoryMetricsService = nullptr;
    std::unique_ptr<ExplorerFacadeActions, decltype(&explorer_facade_actions_free)> m_actions{
        explorer_facade_actions_new(), &explorer_facade_actions_free};
    OpenWithController *m_openWith = nullptr;
    Services::LaunchService *m_launchService = nullptr;
    Services::WindowsLaunchController *m_windowsLaunchController = nullptr;
    Services::WallpaperService *m_wallpaperService = nullptr;
    Services::MimeAppsService *m_mimeAppsService = nullptr;
    Services::IconThemeService *m_iconThemeService = nullptr;
    Runtime::ExplorerRuntimePaths m_runtimePaths;
    std::unique_ptr<ExplorerFacadeModelRevision, decltype(&explorer_facade_model_revision_free)> m_fileModelRevision{
        explorer_facade_model_revision_new(), &explorer_facade_model_revision_free};
    std::unique_ptr<ExplorerFacadeDialog, decltype(&explorer_facade_dialog_free)> m_dialog{
        explorer_facade_dialog_new(), &explorer_facade_dialog_free};
    std::unique_ptr<ExplorerFacadeMetrics, decltype(&explorer_facade_metrics_free)> m_metrics;
};

} // namespace Astrea::Explorer::Native::Backend
