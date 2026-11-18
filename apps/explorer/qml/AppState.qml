pragma Singleton
import QtQuick 2.15
import QtQml 2.15
import Astrea.Explorer.Native 1.0
import "state" as StateModules

QtObject {
    id: state

    signal openWithReady(string path, var applications)
    signal directoryMetricsUpdated(int requestId)
    signal directoryMetricsSuperseded(int requestId)

    readonly property QtObject nativeAppState: NativeAppState
    readonly property bool isPortalDialog: nativeAppState.isPortalDialog
    readonly property string homePath: nativeAppState.homePath
    readonly property string runtimeRoot: nativeAppState.runtimeRoot
    readonly property string backendPath: nativeAppState.backendPath
    readonly property string helperPath: nativeAppState.helperPath
    readonly property string wallpaperManagerPath: nativeAppState.wallpaperManagerPath
    readonly property string astreaLaunch: nativeAppState.astreaLaunch
    readonly property bool windowsLaunchRunning: nativeAppState.windowsLaunchRunning
    readonly property string windowsLaunchStatus: nativeAppState.windowsLaunchStatus
    readonly property string windowsLaunchError: nativeAppState.windowsLaunchError
    readonly property string windowsLaunchRunner: nativeAppState.windowsLaunchRunner
    readonly property string windowsLaunchMachine: nativeAppState.windowsLaunchMachine
    readonly property var windowsLaunchWarnings: nativeAppState.windowsLaunchWarnings
    readonly property int directoryMetricsRequestId: nativeAppState.directoryMetricsRequestId
    readonly property bool directoryMetricsRunning: nativeAppState.directoryMetricsRunning
    readonly property string directoryMetricsState: nativeAppState.directoryMetricsState
    readonly property real directoryMetricsBytes: nativeAppState.directoryMetricsBytes
    readonly property real directoryMetricsFileCount: nativeAppState.directoryMetricsFileCount
    readonly property real directoryMetricsDirectoryCount: nativeAppState.directoryMetricsDirectoryCount
    readonly property real directoryMetricsUnreadableCount: nativeAppState.directoryMetricsUnreadableCount
    readonly property real directoryMetricsScannedEntryCount: nativeAppState.directoryMetricsScannedEntryCount
    readonly property string directoryMetricsError: nativeAppState.directoryMetricsError
    readonly property string networkRootPath: nativeAppState.networkRootPath
    readonly property string trashFilesPath: nativeAppState.trashFilesPath
    readonly property string trashInfoPath: nativeAppState.trashInfoPath
    readonly property string trashVirtualPath: nativeAppState.trashVirtualPath
    readonly property string recentVirtualPath: nativeAppState.recentVirtualPath
    readonly property real minZoom: 0.75
    readonly property real maxZoom: 2.0
    readonly property real thumbnailZoomThreshold: 1.15
    readonly property var thumbnailColumnStops: [18, 14, 10, 7, 5, 4, 3]
    readonly property var thumbnailScaleStops: [1.0, 1.08, 1.16, 1.26, 1.38, 1.65, 2.0]
    readonly property color themeSelected: Theme.selected
    readonly property color themeHover: Theme.hover
    property var scrollPositions: ({})

    property string sortField: nativeAppState.sortField
    property bool sortAsc: nativeAppState.sortAsc
    property bool showHidden: nativeAppState.showHidden
    property bool foldersFirst: nativeAppState.foldersFirst
    property bool groupingEnabled: nativeAppState.groupingEnabled
    property string sidebarFavoritesJson: nativeAppState.sidebarFavoritesJson
    property string sidebarHiddenDefaultFavoritesJson: nativeAppState.sidebarHiddenDefaultFavoritesJson
    property var sidebarFavorites: nativeAppState.sidebarFavorites
    property var sidebarHiddenDefaultFavorites: nativeAppState.sidebarHiddenDefaultFavorites
    readonly property var sidebarFavoritesModel: nativeAppState.sidebarFavoritesModel
    readonly property int sidebarFavoritesRevision: nativeAppState.sidebarFavoritesRevision
    readonly property bool inTrashView: nativeAppState.inTrashView
    readonly property var defaultSidebarFavoritePaths: nativeAppState.defaultSidebarFavoritePaths
    readonly property string effectiveIconTheme: nativeAppState.effectiveIconTheme || ""
    readonly property var iconThemeRevision: nativeAppState.iconThemeRevision || 0

    property string currentPath: nativeAppState.currentPath
    property var history: nativeAppState.history
    property int historyIdx: nativeAppState.historyIdx
    property var tabs: nativeAppState.tabs
    property int activeTabIndex: nativeAppState.activeTabIndex
    property var breadcrumbParts: nativeAppState.breadcrumbParts
    property bool loadingDir: nativeAppState.loadingDir
    property string loadError: nativeAppState.loadError
    property bool dialogActive: nativeAppState.dialogActive
    property string dialogMode: nativeAppState.dialogMode
    property var dialogFilePatterns: nativeAppState.dialogFilePatterns
    property bool remoteDirectoryActive: nativeAppState.remoteDirectoryActive
    property bool searchActive: nativeAppState.searchActive
    property bool searchVisible: nativeAppState.searchVisible
    property string searchQuery: nativeAppState.searchQuery
    property var fileModel: nativeAppState.fileModel
    property int fileModelRevision: nativeAppState.fileModelRevision
    property bool fileModelFilling: nativeAppState.fileModelFilling

    property string selectedFile: nativeAppState.selectedFile
    property var selectedFiles: nativeAppState.selectedFiles
    property var selectedPaths: nativeAppState.selectedPaths
    property int lastSelectedIndex: nativeAppState.lastSelectedIndex

    property var clipboardFiles: nativeAppState.clipboardFiles
    property string clipboardMode: nativeAppState.clipboardMode
    property alias pasteConflictVisible: fileOpsObj.pasteConflictVisible
    property alias pasteConflictItems: fileOpsObj.pasteConflictItems
    property alias pendingPasteFiles: fileOpsObj.pendingPasteFiles
    property alias pendingPasteMode: fileOpsObj.pendingPasteMode
    property alias pendingPasteDestination: fileOpsObj.pendingPasteDestination
    property alias pendingPasteRename: fileOpsObj.pendingPasteRename
    property alias archiveExtractionRunning: fileOpsObj.archiveExtractionRunning
    property alias archiveExtractionProgress: fileOpsObj.archiveExtractionProgress
    property alias archiveExtractionPercent: fileOpsObj.archiveExtractionPercent
    property alias archiveExtractionFileName: fileOpsObj.archiveExtractionFileName
    property alias archiveExtractionStatus: fileOpsObj.archiveExtractionStatus
    property alias archiveExtractionError: fileOpsObj.archiveExtractionError
    property alias archiveExtractionDestination: fileOpsObj.archiveExtractionDestination
    property alias archiveExtractionDoneCount: fileOpsObj.archiveExtractionDoneCount
    property alias archiveExtractionTotalCount: fileOpsObj.archiveExtractionTotalCount
    property alias archiveExtractionRemainingText: fileOpsObj.archiveExtractionRemainingText
    property alias archivePasswordPromptVisible: fileOpsObj.archivePasswordPromptVisible
    property alias archivePassword: fileOpsObj.archivePassword
    property alias archivePasswordError: fileOpsObj.archivePasswordError
    property alias archiveConflictVisible: fileOpsObj.archiveConflictVisible
    property alias archiveConflictDestination: fileOpsObj.archiveConflictDestination
    property alias archiveConflictName: fileOpsObj.archiveConflictName
    property alias archiveWorkflowOccupied: fileOpsObj.archiveWorkflowOccupied
    property alias archiveOperationKind: fileOpsObj.archiveOperationKind
    property alias archiveWorkflowState: fileOpsObj.archiveWorkflowState
    property alias archivePhase: fileOpsObj.archivePhase
    property alias archiveCurrentPath: fileOpsObj.archiveCurrentPath
    property alias archiveCurrentName: fileOpsObj.archiveCurrentName
    property alias archiveBytesDone: fileOpsObj.archiveBytesDone
    property alias archiveBytesTotal: fileOpsObj.archiveBytesTotal
    property alias archiveCapabilities: fileOpsObj.archiveCapabilities
    property alias fileOperationRunning: fileOpsObj.fileOperationRunning
    property alias fileOperationProgress: fileOpsObj.fileOperationProgress
    property alias fileOperationPercent: fileOpsObj.fileOperationPercent
    property alias fileOperationFileName: fileOpsObj.fileOperationFileName
    property alias fileOperationStatus: fileOpsObj.fileOperationStatus
    property alias fileOperationError: fileOpsObj.fileOperationError
    property alias fileOperationDestination: fileOpsObj.fileOperationDestination
    property alias fileOperationDoneCount: fileOpsObj.fileOperationDoneCount
    property alias fileOperationTotalCount: fileOpsObj.fileOperationTotalCount
    property alias fileOperationMode: fileOpsObj.fileOperationMode
    property alias fileOperationState: fileOpsObj.fileOperationState
    property alias fileOperationItems: fileOpsObj.fileOperationItems
    property alias appImageInstallRunning: fileOpsObj.appImageInstallRunning
    property alias wallpaperApplyRunning: fileOpsObj.wallpaperApplyRunning

    property bool showPreview: nativeAppState.showPreview
    property string viewMode: nativeAppState.viewMode
    readonly property bool previewsEnabled: nativeAppState.previewsEnabled
    readonly property string thumbnailPreparationMode: nativeAppState.thumbnailPreparationMode
    function setPreviewsEnabled(enabled) { nativeAppState.previewsEnabled = enabled }
    function setThumbnailPreparationMode(mode) { nativeAppState.setThumbnailPreparationMode(mode) }
    property real zoomLevel: nativeAppState.zoomLevel

    property alias deviceModel: deviceNetObj.deviceModel
    property alias autoMountDeviceIds: deviceNetObj.autoMountDeviceIds
    property alias autoMountDeviceIdsJson: deviceNetObj.autoMountDeviceIdsJson
    property alias deviceOperationPath: deviceNetObj.deviceOperationPath
    property alias deviceOperationType: deviceNetObj.deviceOperationType
    property alias deviceOperationTargetMountPath: deviceNetObj.deviceOperationTargetMountPath
    property alias deviceOperationOpenAfterMount: deviceNetObj.deviceOperationOpenAfterMount
    property alias lastUnmountedMountPath: deviceNetObj.lastUnmountedMountPath
    property alias deviceError: deviceNetObj.deviceError
    property alias networkConnectVisible: deviceNetObj.networkConnectVisible
    property alias networkAddress: deviceNetObj.networkAddress
    property alias networkError: deviceNetObj.networkError
    property alias networkConnecting: deviceNetObj.networkConnecting

    property QtObject fileOps: StateModules.FileOperationsState {
        id: fileOpsObj
        app: state
    }

    property QtObject preview: StateModules.PreviewState {
        id: previewObj
        app: state
    }

    property QtObject deviceNet: StateModules.DeviceNetworkState {
        id: deviceNetObj
        app: state
    }

    property Connections nativeStateConnections: Connections {
        target: state.nativeAppState

        function onCurrentPathChanged() { state.currentPath = state.nativeAppState.currentPath }
        function onHistoryChanged() { state.history = state.nativeAppState.history }
        function onTabsChanged() { state.tabs = state.nativeAppState.tabs }
        function onActiveTabIndexChanged() { state.activeTabIndex = state.nativeAppState.activeTabIndex }
        function onLoadingDirChanged() { state.loadingDir = state.nativeAppState.loadingDir }
        function onLoadErrorChanged() { state.loadError = state.nativeAppState.loadError }
        function onSearchStateChanged() {
            state.searchActive = state.nativeAppState.searchActive
            state.searchVisible = state.nativeAppState.searchVisible
            state.searchQuery = state.nativeAppState.searchQuery
        }
        function onSelectedFileChanged() { state.selectedFile = state.nativeAppState.selectedFile }
        function onSelectedFilesChanged() { state.selectedFiles = state.nativeAppState.selectedFiles }
        function onLastSelectedIndexChanged() { state.lastSelectedIndex = state.nativeAppState.lastSelectedIndex }
        function onFileModelRevisionChanged() { state.fileModelRevision = state.nativeAppState.fileModelRevision }
        function onShowPreviewChanged() {
            state.showPreview = state.nativeAppState.showPreview
            previewObj.showPreview = state.nativeAppState.showPreview
        }
        function onViewModeChanged() {
            state.viewMode = state.nativeAppState.viewMode
            previewObj.viewMode = state.nativeAppState.viewMode
        }
        function onZoomLevelChanged() {
            state.zoomLevel = state.nativeAppState.zoomLevel
            previewObj.zoomLevel = state.nativeAppState.zoomLevel
        }
        function onSortFieldChanged() { state.sortField = state.nativeAppState.sortField }
        function onSortAscChanged() { state.sortAsc = state.nativeAppState.sortAsc }
        function onShowHiddenChanged() { state.showHidden = state.nativeAppState.showHidden }
        function onFoldersFirstChanged() { state.foldersFirst = state.nativeAppState.foldersFirst }
        function onGroupingEnabledChanged() { state.groupingEnabled = state.nativeAppState.groupingEnabled }
        function onSidebarFavoritesJsonChanged() {
            state.sidebarFavoritesJson = state.nativeAppState.sidebarFavoritesJson
            state.sidebarFavorites = state.nativeAppState.sidebarFavorites
        }
        function onSidebarHiddenDefaultFavoritesJsonChanged() {
            state.sidebarHiddenDefaultFavoritesJson = state.nativeAppState.sidebarHiddenDefaultFavoritesJson
            state.sidebarHiddenDefaultFavorites = state.nativeAppState.sidebarHiddenDefaultFavorites
        }
        function onSidebarFavoritesChanged() {
            state.sidebarFavorites = state.nativeAppState.sidebarFavorites
            state.sidebarHiddenDefaultFavorites = state.nativeAppState.sidebarHiddenDefaultFavorites
        }
        function onDialogStateChanged() {
            state.dialogActive = state.nativeAppState.dialogActive
            state.dialogMode = state.nativeAppState.dialogMode
            state.dialogFilePatterns = state.nativeAppState.dialogFilePatterns
        }
        function onClipboardStateChanged() {
            state.clipboardFiles = state.nativeAppState.clipboardFiles
            state.clipboardMode = state.nativeAppState.clipboardMode
            fileOpsObj.clipboardFiles = state.nativeAppState.clipboardFiles
            fileOpsObj.clipboardMode = state.nativeAppState.clipboardMode
        }
        function onFilesystemActionFinished(requestId, operation, ok, data, error) {
            state.filesystemActionFinished(requestId, operation, ok, data, error)
        }
        function onOpenWithReady(path, applications) {
            state.openWithReady(path, applications)
        }
        function onDirectoryMetricsUpdated(requestId) {
            state.directoryMetricsUpdated(requestId)
        }
        function onDirectoryMetricsSuperseded(requestId) {
            state.directoryMetricsSuperseded(requestId)
        }
    }

    onCurrentPathChanged: {
        if (state.currentPath !== state.nativeAppState.currentPath)
            state.navigateTo(state.currentPath)
    }
    onSearchQueryChanged: {
        if (state.searchQuery !== state.nativeAppState.searchQuery)
            state.nativeAppState.searchQuery = state.searchQuery
    }
    onSelectedFileChanged: {
        if (state.selectedFile !== state.nativeAppState.selectedFile)
            state.nativeAppState.selectedFile = state.selectedFile
    }
    onShowPreviewChanged: {
        if (state.showPreview !== state.nativeAppState.showPreview)
            state.nativeAppState.showPreview = state.showPreview
    }
    onViewModeChanged: {
        if (state.viewMode !== state.nativeAppState.viewMode)
            state.nativeAppState.viewMode = state.viewMode
    }
    onSortFieldChanged: {
        if (state.sortField !== state.nativeAppState.sortField)
            state.nativeAppState.sortField = state.sortField
    }
    onSortAscChanged: {
        if (state.sortAsc !== state.nativeAppState.sortAsc)
            state.nativeAppState.sortAsc = state.sortAsc
    }
    onShowHiddenChanged: {
        if (state.showHidden !== state.nativeAppState.showHidden)
            state.nativeAppState.showHidden = state.showHidden
    }
    onFoldersFirstChanged: {
        if (state.foldersFirst !== state.nativeAppState.foldersFirst)
            state.nativeAppState.foldersFirst = state.foldersFirst
    }
    onGroupingEnabledChanged: {
        if (state.groupingEnabled !== state.nativeAppState.groupingEnabled)
            state.nativeAppState.groupingEnabled = state.groupingEnabled
    }
    onZoomLevelChanged: {
        if (state.zoomLevel !== state.nativeAppState.zoomLevel)
            state.nativeAppState.zoomLevel = state.zoomLevel
    }
    onSidebarFavoritesJsonChanged: {
        if (state.sidebarFavoritesJson !== state.nativeAppState.sidebarFavoritesJson)
            state.nativeAppState.sidebarFavoritesJson = state.sidebarFavoritesJson
    }
    onSidebarHiddenDefaultFavoritesJsonChanged: {
        if (state.sidebarHiddenDefaultFavoritesJson !== state.nativeAppState.sidebarHiddenDefaultFavoritesJson)
            state.nativeAppState.sidebarHiddenDefaultFavoritesJson = state.sidebarHiddenDefaultFavoritesJson
    }
    onDialogActiveChanged: {
        if (state.dialogActive !== state.nativeAppState.dialogActive)
            state.nativeAppState.dialogActive = state.dialogActive
    }
    onDialogModeChanged: {
        if (state.dialogMode !== state.nativeAppState.dialogMode)
            state.nativeAppState.dialogMode = state.dialogMode
    }
    onDialogFilePatternsChanged: {
        if (state.dialogFilePatterns.toString() !== state.nativeAppState.dialogFilePatterns.toString())
            state.nativeAppState.dialogFilePatterns = state.dialogFilePatterns
    }

    Component.onCompleted: {
        deferredStartupTimer.restart()
    }

    property Timer deferredStartupTimer: Timer {
        interval: 650
        repeat: false
        onTriggered: {
            nativeAppState.loadRecent()
            deviceNet.loadSavedAutoMounts()
            deviceNet.scheduleStartupDeviceRefresh()
        }
    }

    function isSelected(name) {
        if (!name)
            return false

        const files = selectedFiles
        if (files && files.indexOf(name) !== -1)
            return true

        return name === selectedFile
    }

    function isPathSelected(path) {
        if (!path)
            return false

        const paths = selectedPaths
        return paths && paths.indexOf(path) !== -1
    }
    function clearSelection() { nativeAppState.clearSelection() }
    function handleSelection(name, index, ctrlMode, shiftMode, preserveCurrentSelection) {
        nativeAppState.handleSelection(name, index, ctrlMode, shiftMode, preserveCurrentSelection)
    }
    function selectAll() { nativeAppState.selectAll() }
    function selectByName(name) { nativeAppState.selectByName(name) }
    function selectByPath(path) { nativeAppState.selectByPath(path) }
    function prepareSelectionForDrag(name, index) { nativeAppState.prepareSelectionForDrag(name, index) }

    function tabIndexForId(tabId) {
        var all = nativeAppState.tabs
        for (var index = 0; index < all.length; index++) {
            if (all[index].id === tabId)
                return index
        }
        return -1
    }
    // Folder the tab strip shows after closing the tab at index (only the active tab changes folder).
    function closeTarget(index) {
        var all = nativeAppState.tabs
        if (index < 0 || index >= all.length || all.length <= 1 || index !== nativeAppState.activeTabIndex)
            return ""
        var others = all.slice(0, index).concat(all.slice(index + 1))
        return others[Math.min(index, others.length - 1)].path
    }
    function createTab(initialPath) {
        coverThen(initialPath || "", function() { nativeAppState.createTab(initialPath || "") })
    }
    function closeTab(index) {
        coverThen(closeTarget(index), function() { nativeAppState.closeTab(index) })
    }
    function closeTabById(tabId) {
        var index = tabIndexForId(tabId)
        coverThen(closeTarget(index), function() { nativeAppState.closeTabById(tabId) })
    }
    function switchTabById(tabId) {
        var index = tabIndexForId(tabId)
        coverThen(index >= 0 ? nativeAppState.tabs[index].path : "", function() { nativeAppState.switchTabById(tabId) })
    }
    function tabIndexById(tabId) { return nativeAppState.tabIndexById(tabId) }
    function activeTabId() {
        if (activeTabIndex < 0 || activeTabIndex >= tabs.length)
            return -1
        return tabs[activeTabIndex].id
    }
    function moveTab(fromIndex, toIndex) { nativeAppState.moveTab(fromIndex, toIndex) }
    function switchTab(index) {
        var all = nativeAppState.tabs
        coverThen(index >= 0 && index < all.length ? all[index].path : "", function() { nativeAppState.switchTab(index) })
    }
    // ── Cold-navigation cover ────────────────────────────────────────────
    // Any navigation to an uncached folder first snapshots the file area, so the previous folder stays on
    // screen while the new listing, icons and previews load underneath. Main.qml ends the cover.
    property var coverTarget: null
    property url coverSource: ""
    property bool covering: false
    property int coverRequestToken: 0
    property var pendingCoverCommit: null
    // Timer owned by Main.qml; it commits a navigation whose snapshot never arrived (no frame rendered).
    property var coverFallbackTimer: null

    // Runs commit() once the cover is in place when targetPath is an uncached folder; otherwise runs it at once.
    function coverThen(targetPath, commit) {
        var token = ++state.coverRequestToken
        var coverable = coverTarget !== null && targetPath !== "" && nativeAppState.navigationNeedsCover(targetPath)
        if (!coverable) {
            // Cached, recent, remote and current targets show their content immediately.
            covering = false
            return commit()
        }
        if (covering)
            return commit() // keep the snapshot taken for the cold navigation in flight
        var done = function(snapshotUrl) {
            if (token !== state.coverRequestToken || state.pendingCoverCommit !== done)
                return
            state.pendingCoverCommit = null
            if (snapshotUrl !== "") {
                state.coverSource = snapshotUrl
                commit()
                state.covering = true
            } else {
                commit()
            }
        }
        pendingCoverCommit = done
        if (coverFallbackTimer)
            coverFallbackTimer.restart()
        if (!coverTarget.grabToImage(function(result) { done(result && result.url ? result.url : "") }))
            done("")
        return 0
    }

    function navigateTo(path) { return coverThen(path, function() { return nativeAppState.navigateTo(path) }) }
    function goBack() {
        var index = nativeAppState.historyIdx - 1
        coverThen(index >= 0 ? nativeAppState.history[index] : "", function() { nativeAppState.goBack() })
    }
    function goForward() {
        var index = nativeAppState.historyIdx + 1
        coverThen(index < nativeAppState.history.length ? nativeAppState.history[index] : "",
                  function() { nativeAppState.goForward() })
    }
    function pathComponents() { return nativeAppState.breadcrumbParts }
    function rebuildBreadcrumbs() { return nativeAppState.breadcrumbParts }
    function refreshCurrentFolder() { return nativeAppState.refreshCurrentFolder() }
    function loadDirectory() { return nativeAppState.refreshCurrentFolder() }
    function replaceFileModel(items) { return nativeAppState.replaceFileModel(items) }
    function updateFileModelMetadata(items) { return nativeAppState.updateFileModelMetadata(items) }
    function removePathsFromFileModel(paths) { return nativeAppState.removePathsFromFileModel(paths) }
    function selectedItem() { return nativeAppState.selectedItem() }
    function fileMatchesDialogFilter(fileName, isDir) {
        return nativeAppState.fileMatchesDialogFilter(fileName, isDir)
    }
    function hideSearch() { nativeAppState.hideSearch() }
    function submitSearch(query) { return nativeAppState.submitSearch(currentPath, query || "") }
    function clearSearch() { nativeAppState.clearSearch() }

    function isCutPending(name) { return nativeAppState.isCutPending(name) }
    function isCutPathPending(path) { return nativeAppState.isCutPathPending(path) }
    function joinPath(dirPath, fileName) { return nativeAppState.joinPath(dirPath, fileName) }
    function fileUrlForPath(path) { return nativeAppState.fileUrlForPath(path) }
    function selectedPathsInCurrentFolder() { return nativeAppState.selectedPathsInCurrentFolder() }
    function selectedUriListInCurrentFolder() { return nativeAppState.selectedUriListInCurrentFolder() }
    function copySelected() {
        nativeAppState.copySelected()
        fileOpsObj.clipboardFiles = nativeAppState.clipboardFiles
        fileOpsObj.clipboardMode = nativeAppState.clipboardMode
    }
    function cutSelected() {
        nativeAppState.cutSelected()
        fileOpsObj.clipboardFiles = nativeAppState.clipboardFiles
        fileOpsObj.clipboardMode = nativeAppState.clipboardMode
    }
    function pasteFiles() { fileOps.pasteFiles() }
    function dropFiles(urls, destinationPath, mode) {
        nativeAppState.dropFiles(urls, destinationPath, mode || "copy")
    }
    function dropFilePaths(paths, destinationPath, mode) {
        nativeAppState.dropFilePaths(paths, destinationPath, mode || "copy")
    }
    function resolvePasteConflict(policy) { fileOps.resolvePasteConflict(policy) }
    function renamePasteConflict(newName) { fileOps.renamePasteConflict(newName) }
    function cancelPasteConflict() { fileOps.cancelPasteConflict() }
    function deleteSelected() { fileOps.deleteSelected() }
    function restoreSelected() { fileOps.restoreSelected() }
    function emptyTrash() { fileOps.emptyTrash() }
    function startArchiveExtraction(archivePath, folderName) { fileOps.startArchiveExtraction(archivePath, folderName) }
    function startArchiveExtractionHere(archivePath, destination) {
        fileOps.startArchiveExtractionHere(archivePath, destination)
    }
    function startArchiveExtractionTo(archivePath, destination) {
        fileOps.startArchiveExtractionTo(archivePath, destination)
    }
    function startArchiveExtractionAuto(archivePath, destination) {
        fileOps.startArchiveExtractionAuto(archivePath, destination)
    }
    function submitArchivePassword(password) { fileOps.submitArchivePassword(password) }
    function cancelArchivePassword() { fileOps.cancelArchivePassword() }
    function submitArchiveConflict(policy) { fileOps.submitArchiveConflict(policy) }
    function cancelArchiveConflict() { fileOps.cancelArchiveConflict() }
    function cancelArchiveOperation() { fileOps.cancelArchiveOperation() }
    function startArchiveCreation(sources, archiveName, format, profile) {
        return fileOps.startArchiveCreation(sources, archiveName, format, profile)
    }
    function canonicalArchiveStem(name) { return nativeAppState.canonicalArchiveStem(name) }
    function canExtractArchive(path) { return fileOps.canExtractArchive(path) }
    function pathExists(path) { return fileOps.pathExists(path) }
    function startFolderCompression(folderPath, format) { fileOps.startFolderCompression(folderPath, format) }
    function isAppImageFileName(fileName) { return String(fileName || "").toLowerCase().endsWith(".appimage") }
    function isWallpaperImageFileName(fileName) { return /\.(avif|bmp|gif|heic|heif|jpe?g|png|tif|tiff|webp)$/i.test(String(fileName || "")) }
    function installAppImage(path) { fileOps.installAppImage(path) }
    function setAsWallpaper(path) { fileOps.setAsWallpaper(path) }

   function refreshPreviewMetadata() { preview.refreshPreviewMetadata() }
   function fileIconName(fileName, isFolder, isExecutable) { return preview.fileIconName(fileName, isFolder, isExecutable) }
    function fileIconSource(path, isFolder, isExecutable, size, semanticIconName, devicePixelRatio) {
        return preview.fileIconSource(path, isFolder, isExecutable, size, semanticIconName || "", devicePixelRatio || 1.0)
   }
    function richFileIconSource(path, isFolder, isExecutable, size, semanticIconName, iconNames, iconFileUrl, iconFileVersion, devicePixelRatio) {
        return preview.richFileIconSource(path, isFolder, isExecutable, size, semanticIconName || "", iconNames || [], iconFileUrl || "", iconFileVersion || "", devicePixelRatio || 1.0)
   }
    function emblemIconSource(name, size, devicePixelRatio) { return preview.emblemIconSource(name, size, devicePixelRatio) }
    function portalIconSource(iconName, size, devicePixelRatio) { return preview.portalIconSource(iconName, size, devicePixelRatio) }
    function sidebarIconSource(iconName, size, devicePixelRatio) { return preview.sidebarIconSource(iconName, size, devicePixelRatio) }
    function requestVisibleThumbnailRange(firstIndex, lastIndex, physicalTarget) {
        preview.requestVisibleThumbnailRange(firstIndex, lastIndex, physicalTarget)
    }
    function canLoadThumbnailSynchronously(previewUrl, physicalSize) { return preview.canLoadThumbnailSynchronously(previewUrl, physicalSize) }
    function isThumbnailCached(previewUrl, physicalSize) { return preview.isThumbnailCached(previewUrl, physicalSize) }
    function requestSelectedThumbnail(filePath, physicalTarget) {
        preview.requestSelectedThumbnail(filePath, physicalTarget)
    }
   function requestFileVisualMetadata(firstIndex, lastIndex) { preview.requestFileVisualMetadata(firstIndex, lastIndex) }
   function scheduleVisibleFileVisualMetadata(firstIndex, lastIndex) { preview.scheduleVisibleFileVisualMetadata(firstIndex, lastIndex) }
    function formatSize(bytes) { return preview.formatSize(bytes) }
    function formatDate(date) { return preview.formatDate(date) }
    function itemColor(name, hovered) { return preview.itemColor(name, hovered) }
    function setZoom(level) {
        nativeAppState.setZoom(level)
        previewObj.setZoom(nativeAppState.zoomLevel)
    }
    function increaseZoom() { setZoom(nativeAppState.zoomLevel + 0.1) }
    function decreaseZoom() { setZoom(nativeAppState.zoomLevel - 0.1) }
    function resetZoom() { setZoom(1.0) }
    function syncViewModeWithZoom() {
        nativeAppState.setViewMode(
            nativeAppState.zoomLevel >= thumbnailZoomThreshold ? "icon" : "list")
        previewObj.syncViewModeWithZoom()
    }
    function thumbnailLevel() { return preview.thumbnailLevel() }
    function thumbnailColumnCount() { return preview.thumbnailColumnCount() }
    function thumbnailScale() { return preview.thumbnailScale() }
    function openShellScript(path) { preview.openShellScript(path) }
    function openItem(path, isDir, fileUrl) { preview.openItem(path, isDir, fileUrl) }
    function recordRecentItem(path, isDir, fileUrl) {
        nativeAppState.recordRecentAccess(path, isDir, fileUrl || "")
    }
    signal filesystemActionFinished(int requestId, string operation, bool ok, var data, string error)

    function createFolder(basePath, name) { return nativeAppState.createFolder(basePath, name) }
    function renamePath(sourcePath, newName) { return nativeAppState.renamePath(sourcePath, newName) }
    function requestDirectorySuggestions(basePath, prefix) {
        return nativeAppState.requestDirectorySuggestions(basePath, prefix)
    }
    function checkExecutable(program) { return nativeAppState.checkExecutable(program) }
    function requestProperties(path) { return nativeAppState.requestProperties(path) }
    function requestDirectoryMetrics(paths) { return nativeAppState.requestDirectoryMetrics(paths) }
    function cancelDirectoryMetrics(requestId) { nativeAppState.cancelDirectoryMetrics(requestId) }
    function createDesktopShortcut(path) { return nativeAppState.createDesktopShortcut(path) }
    function requestNetworkMountProbe(rootPath) { return nativeAppState.requestNetworkMountProbe(rootPath) }
    function openWithApplications(path) { return nativeAppState.openWithApplications(path) }
    function launchOpenWith(path, desktopFile) {
        return nativeAppState.launchOpenWith(path, desktopFile)
    }
    function setDefaultOpenWith(path, desktopFile) {
        return nativeAppState.setDefaultOpenWith(path, desktopFile)
    }
    function windowsLaunchProfile(path) { return nativeAppState.windowsLaunchProfile(path) }
    function saveWindowsLaunchProfile(path, profile) {
        return nativeAppState.saveWindowsLaunchProfile(path, profile)
    }
    function windowsProtonVersions() { return nativeAppState.windowsProtonVersions() }
    function launchWindows(path) { return nativeAppState.launchWindows(path) }
    function writePortalResult(json) { return nativeAppState.writePortalResult(json) }
    signal contextMenuOpening(string owner)

    function announceContextMenuOpening(owner) {
        contextMenuOpening(owner || "")
    }

    function normalizeSidebarPath(path) {
        var text = String(path || "")
        if (text.length > 1)
            text = text.replace(/\/+$/, "")
        return text
    }

    function sidebarLabelForPath(path) {
        var cleanPath = normalizeSidebarPath(path)
        if (cleanPath === homePath)
            return "Home Folder"
        if (cleanPath === "/")
            return "System"
        var parts = cleanPath.split("/").filter(Boolean)
        return parts.length > 0 ? parts[parts.length - 1] : cleanPath
    }

    function parseSidebarArray(text) {
        try {
            var parsed = JSON.parse(text || "[]")
            return Array.isArray(parsed) ? parsed : []
        } catch (error) {
            return []
        }
    }

    function loadSidebarFavorites() { }

    function saveSidebarFavorites() {
        nativeAppState.sidebarFavoritesJson = sidebarFavoritesJson
        nativeAppState.sidebarHiddenDefaultFavoritesJson = sidebarHiddenDefaultFavoritesJson
    }

    function isDefaultSidebarFavoritePath(path) {
        var cleanPath = normalizeSidebarPath(path)
        for (var i = 0; i < defaultSidebarFavoritePaths.length; i++) {
            if (normalizeSidebarPath(defaultSidebarFavoritePaths[i]) === cleanPath)
                return true
        }
        return false
    }

    function isDefaultSidebarFavoriteHidden(path) {
        var cleanPath = normalizeSidebarPath(path)
        for (var i = 0; i < sidebarHiddenDefaultFavorites.length; i++) {
            if (normalizeSidebarPath(sidebarHiddenDefaultFavorites[i]) === cleanPath)
                return true
        }
        return false
    }

    function isCustomSidebarFavorite(path) {
        return nativeAppState.isSidebarFavorite(path)
            && !isDefaultSidebarFavoritePath(path)
    }

    function isSidebarFavorite(path) {
        return nativeAppState.isSidebarFavorite(path)
    }

    function canPinSidebarFavorite(path) {
        return nativeAppState.canPinSidebarFavorite(path)
    }

    function visibleDefaultSidebarFavorites(items) {
        return nativeAppState.visibleDefaultSidebarFavorites(items)
    }

    function pinSidebarFavorite(path, label, icon) {
        nativeAppState.pinSidebarFavorite(path, label || "", icon || "")
    }

    function removeSidebarFavorite(path) {
        nativeAppState.removeSidebarFavorite(path)
    }
    function moveSidebarFavorite(path, index) {
        nativeAppState.moveSidebarFavorite(path, index)
    }
    function beginSidebarFavoriteDrag(path) {
        return nativeAppState.beginSidebarFavoriteDrag(path)
    }
    function previewSidebarFavoriteMove(path, index) {
        return nativeAppState.previewSidebarFavoriteMove(path, index)
    }
    function commitSidebarFavoriteDrag() {
        return nativeAppState.commitSidebarFavoriteDrag()
    }
    function cancelSidebarFavoriteDrag() {
        nativeAppState.cancelSidebarFavoriteDrag()
    }

    function isTrashPath(path) {
        return nativeAppState.isTrashPath(path)
    }

    function isRecentPath(path) {
        return nativeAppState.isRecentPath(path)
    }

    function showNetworkConnectDialog() { deviceNet.showNetworkConnectDialog() }
    function hideNetworkConnectDialog() { deviceNet.hideNetworkConnectDialog() }
    function normalizedNetworkAddress() { return deviceNet.normalizedNetworkAddress() }
    function openNetworkBrowser() { deviceNet.openNetworkBrowser() }
    function connectToNetwork() { deviceNet.connectToNetwork() }
    function loadSavedAutoMounts() { deviceNet.loadSavedAutoMounts() }
    function saveAutoMounts() { deviceNet.saveAutoMounts() }
    function isDeviceAutoMount(deviceId) { return deviceNet.isDeviceAutoMount(deviceId) }
    function setDeviceAutoMount(deviceId, enabled) { deviceNet.setDeviceAutoMount(deviceId, enabled) }
    function toggleDeviceAutoMount(deviceId) { deviceNet.toggleDeviceAutoMount(deviceId) }
    function syncDeviceAutoMountFlags() { deviceNet.syncDeviceAutoMountFlags() }
    function replaceDeviceModel(items) { deviceNet.replaceDeviceModel(items) }
    function refreshDevices() { deviceNet.refreshDevices() }
    function ensureAutoMountDevices() { deviceNet.ensureAutoMountDevices() }
    function requestMountDevice(devicePath, fromAutoMount, openAfterMount) { deviceNet.requestMountDevice(devicePath, fromAutoMount, openAfterMount) }
    function requestUnmountDevice(devicePath, mountPath) { deviceNet.requestUnmountDevice(devicePath, mountPath) }
    function requestRemountDevice(devicePath, mountPath, openAfterMount) { deviceNet.requestRemountDevice(devicePath, mountPath, openAfterMount) }
    function syncDeviceBusyFlags() { deviceNet.syncDeviceBusyFlags() }
    function startSearch() { nativeAppState.startSearch() }

    function scrollPositionKey(path, viewMode) {
        return (viewMode || "list") + "::" + (path || "")
    }

    function rememberScrollPosition(path, viewMode, position) {
        if (!path || searchActive)
            return
        if (typeof position !== "number" || isNaN(position))
            return

        var key = scrollPositionKey(path, viewMode)
        var next = {}
        for (var existingKey in scrollPositions)
            next[existingKey] = scrollPositions[existingKey]
        next[key] = Math.max(0, position)
        scrollPositions = next
    }

    function savedScrollPosition(path, viewMode) {
        if (!path || searchActive)
            return 0

        var key = scrollPositionKey(path, viewMode)
        return scrollPositions[key] || 0
    }

    signal dialogFileActivated(string path, string fileUrl)

    onAutoMountDeviceIdsJsonChanged: loadSavedAutoMounts()
}
