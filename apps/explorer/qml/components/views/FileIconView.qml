import QtQuick 2.15
import Astrea.Shared 1.0 as SDK
import QtQuick.Controls 2.15
import QtQuick.Controls.impl 2.15
import QtQuick.Window 2.15
import Astrea.Files 1.0 as AstreaFiles
import "../.."
import "../common" as CommonComponents
import "ViewShared.js" as ViewShared
import "../../utils/ModelAdapters.js" as ModelAdapters

// Icon grid backed by virtualized rows. Each live row owns only one row of
// tiles, and visual metadata updates keep existing tile/Image instances alive.

Item {
    id: root
    signal extractToRequested(string archivePath)
    property ListModel sectionModel: ListModel {}
    // True once the first screen has no pending previews. Latched: scrolling later never clears it.
    property bool firstScreenPreviewsSettled: false

    function collectTiles() {
        var result = []
        var blocks = grid.contentItem.children || []
        for (var blockIndex = 0; blockIndex < blocks.length; blockIndex++) {
            var block = blocks[blockIndex]
            if (!block || !block.flowRef)
                continue
            var tiles = block.flowRef.children || []
            for (var tileIndex = 0; tileIndex < tiles.length; tileIndex++) {
                if (tiles[tileIndex] && tiles[tileIndex].itemSourceIndex !== undefined)
                    result.push(tiles[tileIndex])
            }
        }
        return result
    }

    function evaluateFirstScreenPreviews() {
        if (firstScreenPreviewsSettled || AppState.fileModel.count <= 0)
            return
        var tiles = collectTiles()
        var summary = ViewShared.summarizeVisiblePreviews(tiles, grid)
        if (summary.visible > 0 && !summary.pending) {
            AppState.nativeAppState.traceStartupMilestone("icon_view.first_screen_previews_settled visible=" + summary.visible + " tiles=" + tiles.length + " count=" + AppState.fileModel.count)
            firstScreenPreviewsSettled = true
        }
    }
    property int visualRevision: AppState.fileModelRevision

    function schedulePreviewWork() {
        if (!previewScheduleTimer.running)
            previewScheduleTimer.start()
    }

    Timer {
        id: visualMetadataTimer
        interval: 16
        repeat: false
        onTriggered: root.visualRevision = AppState.fileModelRevision
    }
    property string trackedPath: ""
    property bool scrollSyncReady: false
    property bool restoringScroll: false
    property real pendingRestoreY: 0
    property int restoreAttempts: 0
    property alias restoreRetryTimerRef: restoreRetryTimer
    property string queuedDragItemName: ""
    property int queuedDragItemSourceIndex: -1
    property string queuedDragItemPath: ""
    property string queuedDragItemUrl: ""
    property url queuedDragImageUrl: ""
    property int queuedDragPreviewSize: 48
    property real queuedDragX: 0
    property real queuedDragY: 0
    property bool dragStartScheduled: false
    property bool dragInProgress: false
    readonly property real effectiveDpr: Math.max(0.5, Math.min(4.0,
        Window.window ? Window.window.devicePixelRatio : Screen.devicePixelRatio))
    function physicalDecodeSize(logicalSize) {
        return Math.max(1, Math.ceil(logicalSize * root.effectiveDpr))
    }
    onEffectiveDprChanged: root.schedulePreviewWork()

    // ── Activation ────────────────────────────────────────────────────────
    property string lastActivationCandidatePath: ""
    property double lastActivationCandidateAt: 0
    readonly property int  activationIntervalMs: 450
    readonly property real dragStartThreshold: Math.max(12, Qt.styleHints.startDragDistance || 10)

    function resetActivationCandidate() {
        ViewShared.resetActivationCandidate(root)
    }

    function handlePrimaryItemClick(path, isDir, fileUrl, fileName, index, modifiers) {
        ViewShared.handlePrimaryItemClick(root, AppState, path, isDir, fileUrl, fileName, index, modifiers)
    }

    function clamp(v, lo, hi) { return ViewShared.clamp(v, lo, hi) }

    function prepareScrollRestore(path) {
        ViewShared.prepareScrollRestore(root, AppState, "icon", path)
    }

    function applyPendingScrollRestore() {
        ViewShared.applyPendingScrollRestore(root, AppState, grid)
    }

    function refreshAfterModelChange() {
        if (AppState.fileModelFilling)
            return
        ViewShared.refreshAfterModelChange(
            root,
            AppState,
            grid,
            "icon",
            function() { root.rebuildSectionModel() },
            function() { root.applyPendingScrollRestore() }
        )
        root.schedulePreviewWork()
    }

    function normalizedKind(kind, isDir, name) {
        return ViewShared.normalizedKind(kind, isDir, name)
    }

    function sizeGroup(size, isDir) {
        return ViewShared.sizeGroup(size, isDir)
    }

    function dateGroup(modified) {
        return ViewShared.dateGroup(modified)
    }

    function handleDroppedUrls(drop, destinationPath) {
        return AstreaFiles.DragDropSupport.handleDroppedUrls(AppState, drop, destinationPath)
    }

    function dragPathsForItem(itemName, itemPath) {
        if (AppState.isPathSelected(itemPath) && AppState.selectedPaths.length > 1)
            return AppState.selectedPathsInCurrentFolder()
        return [itemPath]
    }

    function dragUriListForItem(itemName, itemPath, itemUrl) {
        if (AppState.isPathSelected(itemPath) && AppState.selectedPaths.length > 1)
            return AppState.selectedUriListInCurrentFolder()
        return itemUrl || AppState.fileUrlForPath(itemPath)
    }

    function queueIconDrag(itemName, itemSourceIndex, itemPath, itemUrl, dragImageUrl, dragPreviewSize, dragX, dragY) {
        if (dragStartScheduled || dragInProgress)
            return

        queuedDragItemName = itemName
        queuedDragItemSourceIndex = itemSourceIndex
        queuedDragItemPath = itemPath
        queuedDragItemUrl = itemUrl
        queuedDragImageUrl = dragImageUrl
        queuedDragPreviewSize = dragPreviewSize
        queuedDragX = dragX
        queuedDragY = dragY
        dragStartScheduled = true

        Qt.callLater(function() {
            root.dragStartScheduled = false
            if (!root.queuedDragItemPath)
                return

            root.resetActivationCandidate()
            ViewShared.prepareSelectionForDrag(
                AppState,
                root.queuedDragItemName,
                root.queuedDragItemSourceIndex)
            root.queuedDragItemUrl = root.dragUriListForItem(root.queuedDragItemName, root.queuedDragItemPath, root.queuedDragItemUrl)
            root.queuedDragItemPath = root.dragPathsForItem(root.queuedDragItemName, root.queuedDragItemPath).join("\n")

            root.dragInProgress = true
            iconDragProxy.Drag.active = true
            // The argument is the set of actions the source offers, not the
            // preferred one. Offering only Move left copy-only targets (egui /
            // winit apps such as FilmCraft) with an empty action intersection,
            // so the compositor never delivered the drop.
            iconDragProxy.Drag.startDrag(Qt.CopyAction | Qt.MoveAction)
            iconDragProxy.Drag.active = false
            root.dragInProgress = false
            root.cancelQueuedIconDrag()
        })
    }

    function cancelQueuedIconDrag() {
        if (dragInProgress)
            return
        queuedDragItemName = ""
        queuedDragItemSourceIndex = -1
        queuedDragItemPath = ""
        queuedDragItemUrl = ""
        queuedDragImageUrl = ""
        queuedDragPreviewSize = 48
        queuedDragX = 0
        queuedDragY = 0
        dragStartScheduled = false
    }

    function groupLabelForItem(item) {
        return ViewShared.groupLabelForItem(AppState, item)
    }

    function rebuildSectionModel() {
        var groups = []
        var currentGroup = ""
        var firstIndex = 0
        var count = AppState.fileModel.count
        for (var i = 0; i < count; i++) {
            var groupLabel = groupLabelForItem(AppState.fileModel.get(i))
            if (i > 0 && groupLabel !== currentGroup) {
                groups.push({ title: currentGroup, first: firstIndex, count: i - firstIndex })
                firstIndex = i
            }
            currentGroup = groupLabel
        }
        if (count > 0)
            groups.push({ title: currentGroup, first: firstIndex, count: count - firstIndex })

        var rows = []
        var columns = Math.max(1, grid.columns)
        for (var j = 0; j < groups.length; j++) {
            var group = groups[j]
            for (var offset = 0; offset < group.count; offset += columns) {
                rows.push({
                    title: offset === 0 ? group.title : "",
                    lastInGroup: offset + columns >= group.count,
                    firstSourceIndex: group.first + offset,
                    itemCount: Math.min(columns, group.count - offset)
                })
            }
        }

        // Update rows in place. A row whose layout is unchanged keeps its
        // delegate, so its thumbnail Image is not reloaded after a refresh.
        for (var r = 0; r < rows.length; r++) {
            var row = rows[r]
            if (r >= sectionModel.count) {
                sectionModel.append(row)
                continue
            }
            var current = sectionModel.get(r)
            if (current.title !== row.title || current.lastInGroup !== row.lastInGroup
                    || current.firstSourceIndex !== row.firstSourceIndex
                    || current.itemCount !== row.itemCount)
                sectionModel.set(r, row)
        }
        if (sectionModel.count > rows.length)
            sectionModel.remove(rows.length, sectionModel.count - rows.length)
        root.visualRevision = AppState.fileModelRevision
    }

    function syncSectionModelMetadata() {
        if (!AppState.fileModelFilling && !visualMetadataTimer.running)
            visualMetadataTimer.start()
    }

    // ── Shared helpers ────────────────────────────────────────────────────
    Item {
        id: contextMenu
        anchors.fill: parent
        z: 1000

        function openAt(x, y, path, isDir, url) {
            if (contextMenuLoader.item)
                contextMenuLoader.item.openAt(x, y, path, isDir, url)
        }

        Component {
            id: contextMenuComponent
            CommonComponents.FileContextMenu {}
        }

        Loader {
            id: contextMenuLoader
            anchors.fill: parent
            active: !AppState.dialogActive
            sourceComponent: contextMenuComponent
            onLoaded: {
                item.clipboardProxy = clipboardProxy
                item.menuOwner = "file-icon"
            }
        }

        Connections {
            target: contextMenuLoader.item
            function onExtractToRequested(archivePath) {
                root.extractToRequested(archivePath)
            }
        }
    }

    TextEdit {
        id: clipboardProxy
        visible: false
        function copyPath(path) {
            text = path; forceActiveFocus(); select(0, path.length); copy(); text = ""
        }
    }

    Connections {
        target: AppState.fileModel
        function onCountChanged() {
            // Cold navigation clears the native model while loading. Remove
            // stale rows immediately instead of displaying empty file tiles.
            if (AppState.fileModel.count === 0) {
                root.sectionModel.clear()
                // A new folder earns its first screen again.
                root.firstScreenPreviewsSettled = false
            } else {
                root.refreshAfterModelChange()
            }
        }
    }

    Connections {
        target: AppState
        function onSortFieldChanged() { root.rebuildSectionModel() }
        function onSortAscChanged() { root.rebuildSectionModel() }
        function onGroupingEnabledChanged() { root.rebuildSectionModel() }
        function onFileModelRevisionChanged() { root.syncSectionModelMetadata() }
        function onFileModelFillingChanged() {
            if (!AppState.fileModelFilling)
                root.refreshAfterModelChange()
        }
        function onLoadingDirChanged() {
            if (AppState.loadingDir)
                root.prepareScrollRestore(AppState.currentPath)
            else
                root.applyPendingScrollRestore()
        }
        function onCurrentPathChanged() {
            if (root.trackedPath && root.trackedPath !== AppState.currentPath)
                AppState.rememberScrollPosition(root.trackedPath, "icon", grid.contentY)
            root.prepareScrollRestore(AppState.currentPath)
            root.rebuildSectionModel()
            root.schedulePreviewWork()
        }
    }

    Component.onCompleted: {
        rebuildSectionModel()
        prepareScrollRestore(AppState.currentPath)
        Qt.callLater(function() { root.applyPendingScrollRestore() })
    }

    DropArea {
        anchors.fill: parent

        onDropped: function(drop) {
            if (drop.accepted)
                return
            root.handleDroppedUrls(drop, AppState.currentPath)
        }
    }

    Timer {
        id: restoreRetryTimer
        interval: 35
        repeat: false
        onTriggered: root.applyPendingScrollRestore()
    }

    Item {
        id: iconDragProxy
        x: root.queuedDragX - width / 2
        y: root.queuedDragY - height / 2
        width: root.queuedDragPreviewSize
        height: root.queuedDragPreviewSize
        visible: root.dragInProgress
        opacity: 0
        z: 9999
        Drag.dragType: Drag.Automatic
        Drag.supportedActions: Qt.CopyAction | Qt.MoveAction
        Drag.mimeData: ({
            "text/uri-list": root.queuedDragItemUrl,
            "text/plain": root.queuedDragItemPath,
            "application/x-astrea-explorer-internal-drag": "move"
        })
       Drag.imageSource: root.queuedDragImageUrl
        Drag.imageSourceSize: Qt.size(
            root.physicalDecodeSize(root.queuedDragPreviewSize),
            root.physicalDecodeSize(root.queuedDragPreviewSize))
        Drag.hotSpot: Qt.point(width / 2, height / 2)
    }

    // ── Sectioned icon view ───────────────────────────────────────────────
    ListView {
        id: grid
        readonly property bool compactLayout: width < 920
        readonly property int sideMargin: compactLayout ? 8 : 14
        anchors { fill: parent; margins: grid.sideMargin }
        model: root.sectionModel
        clip: true
        // Virtualize by row. Section/header geometry remains independent of
        // Qt's delegate pool, while decoded thumbnails live in the provider cache.
        reuseItems: false
        cacheBuffer: Math.max(height * 2, tileHeight * 10)

        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

        // ── Tile metrics (computed once, read by every delegate) ───────────
        readonly property var   absoluteTileWidths: [72, 90, 120, 160, 220, 300, 400]
        readonly property int   minimumTileWidth: compactLayout ? 76 : 88
        readonly property int   preferredTileWidth: {
            var baseWidth = AppState.isPortalDialog
                ? 100
                : absoluteTileWidths[AppState.thumbnailLevel()]
            return compactLayout ? Math.max(minimumTileWidth, baseWidth - 20) : baseWidth
        }
        readonly property int   columns: Math.max(1, Math.floor(width / preferredTileWidth))
        readonly property int   tileWidth: Math.max(minimumTileWidth, Math.floor(width / columns))
        readonly property var   thumbnailFillRatios: [0.55, 0.55, 0.55, 0.55, 0.55, 0.74, 0.78]
        readonly property var   previewFillRatios: [0.82, 0.82, 0.82, 0.82, 0.86, 0.96, 0.98]
        readonly property int   iconSize:   AppState.isPortalDialog
                                            ? Math.round(tileWidth * 0.68)
                                            : Math.round(tileWidth * thumbnailFillRatios[AppState.thumbnailLevel()])
        // Keep the previous raster during interactive resizing, then request
        // the exact final logical size (physical pixels are rounded up below).
        property int iconDecodeSize: Math.max(1, Math.min(512, iconSize))
        function commitIconRasterSize() {
            iconRasterTimer.stop()
            iconDecodeSize = Math.max(1, Math.min(512, iconSize))
        }
        onIconSizeChanged: iconRasterTimer.restart()
        Timer {
            id: iconRasterTimer
            interval: 120
            onTriggered: grid.commitIconRasterSize()
        }
        Connections {
            target: AppState
            function onZoomLevelChanged() { Qt.callLater(grid.commitIconRasterSize) }
        }
        readonly property int   iconDecodePhysicalSize: root.physicalDecodeSize(iconDecodeSize)
        readonly property var   previewReqSizes: [128, 128, 160, 192, 256, 320, 384]
        readonly property int   previewReqSize: AppState.isPortalDialog ? 160 : previewReqSizes[AppState.thumbnailLevel()]
        readonly property int   previewReqPhysicalSize: root.physicalDecodeSize(previewReqSize)
        readonly property int   fontSize:   Math.round(11 + AppState.thumbnailLevel())
        readonly property int   textHeight: Math.round(fontSize * 1.4)
        readonly property int   tilePad:    compactLayout ? 2 : 3
        readonly property int   iconTopPad: AppState.thumbnailLevel() >= 5 ? 6 : 8
        readonly property int   labelTopGap: AppState.thumbnailLevel() >= 5 ? 14 : 6
        readonly property int   labelBottomPad: AppState.thumbnailLevel() >= 5 ? 12 : 0
        readonly property int   hlWidth:    tileWidth  - tilePad * 2
        readonly property int   hlHeight:   iconTopPad + iconSize + labelTopGap + textHeight + labelBottomPad
        readonly property int   tileHeight: hlHeight + tilePad * 2

        // ── Visible preview scheduling ────────────────────────────────────
        function scheduleVisible() {
            if (AppState.fileModel.count <= 0)
                return
            var firstSource = -1
            var lastSource = -1
            var blocks = grid.contentItem.children || []
            for (var blockIndex = 0; blockIndex < blocks.length; blockIndex++) {
                var block = blocks[blockIndex]
                if (!block || !block.flowRef)
                    continue
                var tiles = block.flowRef.children || []
                for (var tileIndex = 0; tileIndex < tiles.length; tileIndex++) {
                    var tile = tiles[tileIndex]
                    if (!tile || tile.itemSourceIndex === undefined)
                        continue
                    var tilePosition = tile.mapToItem(grid, 0, 0)
                    if (tilePosition.y + tile.height < 0 || tilePosition.y > grid.height)
                        continue
                    var sourceIndex = tile.itemSourceIndex
                    if (firstSource < 0)
                        firstSource = sourceIndex
                    else
                        firstSource = Math.min(firstSource, sourceIndex)
                    lastSource = Math.max(lastSource, sourceIndex)
                }
            }
            if (firstSource < 0 || lastSource < firstSource)
                return
            var pad = grid.columns * 2
            AppState.requestVisibleThumbnailRange(
                Math.max(0, firstSource - pad),
                Math.min(AppState.fileModel.count - 1, lastSource + pad),
                grid.previewReqPhysicalSize)
            AppState.scheduleVisibleFileVisualMetadata(
                Math.max(0, firstSource - pad),
                Math.min(AppState.fileModel.count - 1, lastSource + pad))
            root.evaluateFirstScreenPreviews()
        }

        onContentYChanged: {
            root.schedulePreviewWork()
            if (root.scrollSyncReady && !root.restoringScroll && root.trackedPath === AppState.currentPath)
                AppState.rememberScrollPosition(root.trackedPath, "icon", contentY)
        }
        onColumnsChanged: Qt.callLater(root.refreshAfterModelChange)
        onWidthChanged: {
            root.schedulePreviewWork()
            root.applyPendingScrollRestore()
        }
        onHeightChanged: {
            root.schedulePreviewWork()
            root.applyPendingScrollRestore()
        }
        onContentHeightChanged: root.applyPendingScrollRestore()
        Component.onCompleted: {
            // Detach the initial binding; later resize requests are debounced.
            commitIconRasterSize()
            Qt.callLater(grid.commitIconRasterSize)
            root.schedulePreviewWork()
        }

        // While a cover waits for this folder's first screen, schedule its previews on the next frame instead of
        // after the 80 ms debounce that only coalesces scrolling.
        Timer {
            id: previewScheduleTimer
            interval: AppState.covering ? 16 : 80
            repeat: false
            onTriggered: grid.scheduleVisible()
        }

        // Content-coordinate point to file tile. Rows are looked up first, then
        // the tile inside the row's Flow, so gaps after a partial row stay background.
        function fileTileAt(pointX, pointY) {
            const block = grid.itemAt(pointX, pointY)
            if (!block || !block.flowRef)
                return null
            const point = block.flowRef.mapFromItem(grid.contentItem, pointX, pointY)
            const tile = block.flowRef.childAt(point.x, point.y)
            return tile && tile.itemPath ? tile : null
        }


        TapHandler {
            acceptedButtons: Qt.LeftButton
            gesturePolicy: TapHandler.ReleaseWithinBounds

            onTapped: function(eventPoint, button) {
                if (grid.fileTileAt(eventPoint.position.x + grid.contentX, eventPoint.position.y + grid.contentY))
                    return
                root.resetActivationCandidate()
                ViewShared.focusFileSurface(root)
                AppState.clearSelection()
            }
        }

        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.RightButton
            propagateComposedEvents: true
            z: 2

            onPressed: function(mouse) {
                if (grid.fileTileAt(mouse.x + grid.contentX, mouse.y + grid.contentY)) {
                    mouse.accepted = false
                    return
                }

                root.resetActivationCandidate()
                ViewShared.focusFileSurface(root)
                AppState.clearSelection()
                const pt = mapToItem(contextMenu, mouse.x, mouse.y)
                contextMenu.openAt(pt.x + 6, pt.y + 6,
                                   AppState.currentPath, true,
                                   AppState.fileUrlForPath(AppState.currentPath))
            }
        }

        // Ordinary wheel/trackpad input is handled by ListView and system
        // style hints. Intercept only Ctrl+wheel for the existing zoom shortcut.
        WheelHandler {
            target: null
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            acceptedModifiers: Qt.ControlModifier
            onWheel: function(event) {
                const delta = event.angleDelta.y || event.pixelDelta.y
                if (AppState.isPortalDialog || delta === 0) {
                    event.accepted = false
                    return
                }
                delta > 0 ? AppState.increaseZoom() : AppState.decreaseZoom()
                event.accepted = true
            }
        }

        delegate: Item {
            id: sectionBlock
            required property string title
            required property int firstSourceIndex
            required property int itemCount
            required property bool lastInGroup
            readonly property var flowRef: sectionFlow

            width: grid.width
            height: sectionHeader.height + (title !== "" ? 8 : 0) + grid.tileHeight + (lastInGroup ? 8 : 0)

            Text {
                id: sectionHeader
                anchors {
                    left: parent.left
                    leftMargin: 6
                    top: parent.top
                }
                visible: title !== ""
                height: visible ? implicitHeight : 0
                text: title
                color: Theme.accent
                font.pixelSize: 12
                font.weight: Font.DemiBold
            }

            Flow {
                id: sectionFlow
                anchors {
                    top: sectionHeader.bottom
                    topMargin: title !== "" ? 8 : 0
                    left: parent.left
                    right: parent.right
                }
                spacing: 0

                Repeater {
                    model: sectionBlock.itemCount

                    delegate: Item {
                        id: tile
                        required property int index

                        readonly property int itemSourceIndex: sectionBlock.firstSourceIndex + index
                        readonly property string itemPath: liveItem.filePath || ""
                        readonly property string itemUrl: liveItem.fileUrl || ""
                        readonly property bool itemIsDir: Boolean(liveItem.fileIsDir)
                        readonly property bool itemExecutable: Boolean(liveItem.fileExecutable)
                        readonly property string itemName: liveItem.fileName || ""
                        readonly property var liveItem: {
                            var revision = root.visualRevision
                            if (itemSourceIndex >= 0 && itemSourceIndex < AppState.fileModel.count) {
                                return AppState.fileModel.get(itemSourceIndex) || ({})
                            }
                            return ({})
                        }
                        readonly property string cachedIconName: liveItem.fileIconName || ""
                        readonly property var    itemIconNames: liveItem.fileIconNames || []
                        readonly property var    itemIconFileUrl: liveItem.fileIconFileUrl || ""
                        readonly property string itemIconFileVersion: liveItem.fileIconFileVersion || ""
                        readonly property var    itemEmblemNames: ModelAdapters.stringList(liveItem.fileEmblemNames)
                        readonly property string livePreviewUrl: liveItem.filePreviewUrl || ""
                        readonly property bool   isPreviewable: AppState.previewsEnabled &&
                                                                !itemIsDir &&
                                                                livePreviewUrl !== ""
                        readonly property bool   hasPreview: livePreviewUrl !== ""
                        property url    activePreviewUrl: isPreviewable ? livePreviewUrl : ""
                        // Path whose preview pixels were last Ready. Compared with itemPath rather than
                        // reset, so a reused delegate never shows the previous file's pixels and no
                        // reset ordering can strand the fallback after a cached Ready.
                        property string shownPreviewPath: ""
                        readonly property bool   previewShown: itemPath !== "" && shownPreviewPath === itemPath
                        // A tile still owes its first-screen preview while it is shown-pending: a previewable
                        // tile that has not Ready/Error yet, or a direct image whose preview URL has not
                        // arrived yet (the URL is only assigned once the visible range is requested).
                        readonly property bool   previewPending: isPreviewable
                            ? !(previewShown || previewImage.status === Image.Error)
                            : (AppState.previewsEnabled && !itemIsDir && livePreviewUrl === ""
                               && ViewShared.isDirectImageName(itemName))
                        onPreviewPendingChanged: root.evaluateFirstScreenPreviews()
                        readonly property int    previewRequestSize: grid.previewReqSize
                        readonly property int    previewDisplaySize: Math.min(grid.iconSize, Math.round(grid.iconSize * grid.previewFillRatios[AppState.thumbnailLevel()]))
                        readonly property int    dragPreviewSize: Math.max(48, Math.round(grid.iconSize * 0.78))
                        readonly property url    dragImageUrl: AstreaFiles.DragDropSupport.dragImageUrl(
                                                   isPreviewable && activePreviewUrl ? activePreviewUrl : "",
                                                    AppState.richFileIconSource(itemPath, itemIsDir, itemExecutable, dragPreviewSize, cachedIconName, itemIconNames, itemIconFileUrl, itemIconFileVersion, root.effectiveDpr))

                        onItemPathChanged: {
                            // Reset pointer state when a row refers to a different file.
                            dragging = false
                            pressX = 0
                            pressY = 0
                        }

                        property bool dragging: false
                        property real pressX: 0
                        property real pressY: 0

                        width: grid.tileWidth
                        height: grid.hlHeight + grid.tilePad * 2
                        opacity: (AppState.isCutPathPending(itemPath) || liveItem.fileHidden) ? 0.4 : 1.0

                        Rectangle {
                            id: hl
                            width: grid.hlWidth; height: grid.hlHeight
                            x: Math.round((parent.width - width)  / 2)
                            y: grid.tilePad
                            radius: 8
                            color: AppState.isPathSelected(itemPath)
                                   ? Theme.selected
                                   : folderDropTarget.containsDrag ? Qt.rgba(0.49, 0.72, 0.97, 0.18)
                                   : tileHover.hovered ? Theme.hover : "transparent"
                        }

                        Item {
                            id: iconSlot
                            width: grid.iconSize; height: grid.iconSize
                            x: Math.round((parent.width - width) / 2)
                            y: hl.y + grid.iconTopPad

                            SDK.AstreaFileIcon {
                                anchors.centerIn: parent
                               // Keep the fallback hidden while the shown preview is only being replaced.
                               visible: !tile.isPreviewable || !tile.previewShown || previewImage.status === Image.Error
                               source: AppState.richFileIconSource(tile.itemPath, tile.itemIsDir, tile.itemExecutable, grid.iconDecodeSize, tile.cachedIconName, tile.itemIconNames, tile.itemIconFileUrl, tile.itemIconFileVersion, root.effectiveDpr)
                                width: grid.iconSize; height: grid.iconSize
                                asynchronous: false
                                retainWhileLoading: true
                                iconSize: grid.iconDecodeSize
                                maximumPresentationLogicalSize: grid.iconDecodeSize
                                devicePixelRatioOverride: root.effectiveDpr
                                sourceSize: Qt.size(grid.iconDecodePhysicalSize, grid.iconDecodePhysicalSize)
                            }

                            Image {
                                id: previewImage
                                anchors.centerIn: parent
                                visible: tile.isPreviewable && tile.previewShown && status !== Image.Error
                                width: tile.previewDisplaySize; height: tile.previewDisplaySize
                                asynchronous: true
                                cache: true
                                retainWhileLoading: true
                                smooth: true
                                mipmap: true
                                fillMode: Image.PreserveAspectFit

                                onStatusChanged: {
                                    if (status === Image.Ready) {
                                        AppState.nativeAppState.traceStartupMilestone("thumbnail.ready " + tile.itemName)
                                        synchronizeReadyPreview()
                                    }
                                }

                                // Decoded thumbnails load synchronously so a return visit never shows
                                // the fallback. Set imperatively: asynchronous must change before source
                                // and sourceSize, or a reused delegate could decode a miss on the GUI thread.
                                // A cache hit can replace Ready pixels without another status
                                // transition. Resolve ownership after the delegate bindings settle.
                                function synchronizeReadyPreview() {
                                    const preview = tile.activePreviewUrl.toString()
                                    const expected = preview !== ""
                                        ? Qt.resolvedUrl("image://astrea-thumbnails/" + encodeURIComponent(preview)).toString()
                                        : ""
                                    if (tile.itemPath !== "" && status === Image.Ready
                                            && source.toString() === expected)
                                        tile.shownPreviewPath = tile.itemPath
                                }
                                function reload() {
                                    const preview = tile.activePreviewUrl.toString()
                                    const physicalSize = grid.previewReqPhysicalSize
                                    // Small validated disk-cache PNGs are ready in this frame,
                                    // including cold startup and a return after RAM-cache eviction.
                                    asynchronous = preview === ""
                                        || !AppState.canLoadThumbnailSynchronously(tile.activePreviewUrl, physicalSize)
                                    sourceSize = Qt.size(physicalSize, physicalSize)
                                    source = preview !== "" ? "image://astrea-thumbnails/" + encodeURIComponent(preview) : ""
                                    Qt.callLater(synchronizeReadyPreview)
                                }
                                Component.onCompleted: reload()
                                Connections {
                                    target: tile
                                    function onActivePreviewUrlChanged() { previewImage.reload() }
                                    function onItemPathChanged() { Qt.callLater(previewImage.synchronizeReadyPreview) }
                                }
                                Connections {
                                    target: grid
                                    function onPreviewReqPhysicalSizeChanged() { previewImage.reload() }
                                }
                            }

                            Repeater {
                                model: Math.min(3, ModelAdapters.listCount(tile.itemEmblemNames))
                                delegate: Image {
                                    width: 18; height: 18
                                   x: iconSlot.width - width - index * 20
                                   y: iconSlot.height - height
                                   source: AppState.emblemIconSource(ModelAdapters.listAt(tile.itemEmblemNames, index), 18, root.effectiveDpr)
                                    visible: source !== ""
                                    asynchronous: false
                                   cache: true
                                   smooth: true
                                   sourceSize: Qt.size(root.physicalDecodeSize(18), root.physicalDecodeSize(18))
                                }
                            }
                        }

                        Text {
                            width: grid.hlWidth - 8
                            height: grid.textHeight
                            x: Math.round((parent.width - width) / 2)
                            y: iconSlot.y + iconSlot.height + grid.labelTopGap
                            text: itemName
                            color: Theme.text
                            font { pixelSize: grid.fontSize; weight: Font.Normal }
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment:   Text.AlignVCenter
                            wrapMode: Text.NoWrap
                            maximumLineCount: 1
                            elide: Text.ElideRight
                        }

                        HoverHandler {
                            id: tileHover
                        }

                        MouseArea {
                            id: tileMouse
                            anchors.fill: hl
                            z: 1
                            acceptedButtons: Qt.LeftButton | Qt.RightButton
                            hoverEnabled: true
                            scrollGestureEnabled: false
                            cursorShape: Qt.PointingHandCursor

                            onPressed: function(mouse) {
                                if (mouse.button === Qt.RightButton) {
                                    mouse.accepted = true
                                    root.cancelQueuedIconDrag()
                                    tile.dragging = false
                                    ViewShared.focusFileSurface(root)
                                    AppState.handleSelection(
                                        itemName, itemSourceIndex, false, false, true)
                                    root.resetActivationCandidate()
                                    const pt = tileMouse.mapToItem(contextMenu, mouse.x, mouse.y)
                                    contextMenu.openAt(pt.x + 6, pt.y + 6, itemPath, itemIsDir, itemUrl)
                                    return
                                }
                                root.cancelQueuedIconDrag()
                                tile.pressX = mouse.x; tile.pressY = mouse.y; tile.dragging = false
                            }

                            onPositionChanged: function(mouse) {
                                if (tile.dragging || !(pressedButtons & Qt.LeftButton)) return
                                const dist = Math.abs(mouse.x - tile.pressX) + Math.abs(mouse.y - tile.pressY)
                                if (dist < root.dragStartThreshold) return
                                tile.dragging = true
                                const pos = tileMouse.mapToItem(root, mouse.x, mouse.y)
                                root.queueIconDrag(
                                    itemName,
                                    itemSourceIndex,
                                    itemPath,
                                    itemUrl,
                                    dragImageUrl,
                                    dragPreviewSize,
                                    pos.x,
                                    pos.y
                                )
                            }

                            onClicked: function(mouse) {
                                root.cancelQueuedIconDrag()
                                tile.dragging = false
                                if (mouse.button === Qt.LeftButton) {
                                    ViewShared.focusFileSurface(root)
                                    root.handlePrimaryItemClick(
                                        itemPath, itemIsDir, itemUrl, itemName, itemSourceIndex, mouse.modifiers)
                                    return
                                }
                            }

                            onReleased: {
                                if (!root.dragInProgress) {
                                    root.cancelQueuedIconDrag()
                                    tile.dragging = false
                                }
                            }
                            onCanceled: {
                                if (!root.dragInProgress) {
                                    root.cancelQueuedIconDrag()
                                    tile.dragging = false
                                }
                            }
                        }

                        DropArea {
                            id: folderDropTarget
                            anchors.fill: hl
                            z: 0
                            enabled: itemIsDir

                            onDropped: function(drop) {
                                if (drop.accepted)
                                    return
                                tile.dragging = false
                                root.handleDroppedUrls(drop, itemPath)
                            }
                        }
                    }
                }
            }
        }
    }
}
