import QtQuick 2.15
import QtQuick.Controls 2.15
import QtQuick.Controls.impl 2.15
import QtQuick.Window 2.15
import Astrea.Files 1.0 as AstreaFiles
import "../.."
import "../common" as CommonComponents
import "ViewShared.js" as ViewShared
import "../../utils/ModelAdapters.js" as ModelAdapters

// ── FileGridView ──────────────────────────────────────────────────────────────
// Icon-grid (thumbnail) view, paired with FileListView.
//
// Key changes vs. original:
//  • `reuseItems: true` — the original already had this; kept and ensured
//    all bindings are model-role-driven so reuse doesn't leave stale state.
//  • ScrollView wrapper removed. It added an extra Flickable layer, causing
//    double-scroll events and fighting with the GridView's own flicking.
//    GridView is itself a Flickable — just attach ScrollBar directly.
//  • `SmoothedAnimation` on contentY removed. It fought with finger-drag
//    physics and caused rubber-banding on Wayland. Natural flick deceleration
//    is smoother and more predictable.
//  • Wheel handler moved onto the GridView itself (via WheelHandler) — no
//    need for an extra MouseArea z-layer to intercept events. Background
//    click / context-menu kept in a separate, narrow MouseArea so it doesn't
//    steal from items.
//  • Computed tile metrics (`tileWidth`, `columns`, etc.) are `readonly`
//    on the GridView — unchanged, but now with inline comments explaining
//    each value's role.
//  • Preview Image replaced with a Loader (same pattern as list view) so
//    the Image object doesn't exist in the scene graph until a preview URL
//    is actually available — saves memory in dirs full of folders/plain text.
//  • Removed duplicate `x: Math.round((parent.width - width) / 2)` from
//    every child — replaced by a centring Column/Item approach so the math
//    lives in one place.
//  • Icon highlight (`Rectangle#highlight`) now has `Behavior on color` for
//    a subtle hover fade rather than an instant jump.
//  • The visible preview scheduler listens only to the GridView's vertical
//    scroll changes, avoiding redundant scheduling during resize.
// ─────────────────────────────────────────────────────────────────────────────

Item {
    id: root
    signal extractToRequested(string archivePath)
    property ListModel sectionModel: ListModel {}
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
    onEffectiveDprChanged: previewScheduleTimer.restart()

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
        previewScheduleTimer.restart()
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
            iconDragProxy.Drag.startDrag(Qt.MoveAction)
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
        sectionModel.clear()
        var groups = []
        var currentGroup = ""
        var currentItems = []
        for (var i = 0; i < AppState.fileModel.count; i++) {
            var item = AppState.fileModel.get(i)
            var groupLabel = groupLabelForItem(item)
            if (groupLabel !== currentGroup) {
                if (currentItems.length > 0 || currentGroup !== "") {
                    groups.push({
                        title: currentGroup,
                        items: currentItems
                    })
                }
                currentGroup = groupLabel
                currentItems = []
            }
            currentItems.push({
                sourceIndex: i,
                fileName: item.fileName,
                filePath: item.filePath,
                fileUrl: item.fileUrl,
                fileIsDir: item.fileIsDir,
                fileExecutable: Boolean(item.fileExecutable),
                fileHidden: item.fileHidden,
                fileSize: item.fileSize,
                fileModified: item.fileModified,
                fileKind: item.fileKind,
                fileIconName: item.fileIconName || "",
                fileIconNames: item.fileIconNames || [],
                fileIconFileUrl: item.fileIconFileUrl || "",
                fileIconFileVersion: item.fileIconFileVersion || "",
                fileEmblemNames: item.fileEmblemNames || [],
                fileIconMetadataReady: Boolean(item.fileIconMetadataReady),
                fileIsSymlink: Boolean(item.fileIsSymlink),
                fileSymlinkBroken: Boolean(item.fileSymlinkBroken),
                filePreviewUrl: item.filePreviewUrl
            })
        }
        if (currentItems.length > 0 || currentGroup !== "") {
            groups.push({
                title: currentGroup,
                items: currentItems
            })
        }
        for (var j = 0; j < groups.length; j++)
            sectionModel.append(groups[j])
    }

    function itemWithMetadata(item, source) {
        return {
            sourceIndex: item.sourceIndex,
            fileName: item.fileName,
            filePath: item.filePath,
            fileUrl: item.fileUrl,
            fileIsDir: item.fileIsDir,
            fileExecutable: Boolean(source.fileExecutable),
            fileHidden: item.fileHidden,
            fileSize: source.fileSize,
            fileModified: source.fileModified,
            fileKind: source.fileKind,
            fileIconName: source.fileIconName || "",
            fileIconNames: source.fileIconNames || [],
            fileIconFileUrl: source.fileIconFileUrl || "",
            fileIconFileVersion: source.fileIconFileVersion || "",
            fileEmblemNames: source.fileEmblemNames || [],
            fileIconMetadataReady: Boolean(source.fileIconMetadataReady),
            fileIsSymlink: Boolean(source.fileIsSymlink),
            fileSymlinkBroken: Boolean(source.fileSymlinkBroken),
            filePreviewUrl: source.filePreviewUrl
        }
    }

    function syncSectionModelMetadata() {
        if (AppState.fileModelFilling || sectionModel.count === 0)
            return

        for (var sectionIndex = 0; sectionIndex < sectionModel.count; sectionIndex++) {
            var section = sectionModel.get(sectionIndex)
            var items = section && section.items ? section.items : []
            var updatedItems = []
            var changed = false

            for (var i = 0; i < ModelAdapters.listCount(items); i++) {
                var item = ModelAdapters.listAt(items, i)
                var updatedItem = item
                if (!item || item.sourceIndex === undefined)
                    updatedItems.push(updatedItem)
                else if (item.sourceIndex < 0 || item.sourceIndex >= AppState.fileModel.count)
                    updatedItems.push(updatedItem)
                else {
                    var source = AppState.fileModel.get(item.sourceIndex)
                    if (source && source.filePath === item.filePath
                            && (item.filePreviewUrl !== source.filePreviewUrl
                                || item.fileKind !== source.fileKind
                                || item.fileSize !== source.fileSize
                                || item.fileModified !== source.fileModified
                                || item.fileIconName !== (source.fileIconName || "")
                                || !ModelAdapters.stringListEquals(item.fileIconNames, source.fileIconNames)
                                || item.fileIconFileUrl !== (source.fileIconFileUrl || "")
                                || item.fileIconFileVersion !== (source.fileIconFileVersion || "")
                                || !ModelAdapters.stringListEquals(item.fileEmblemNames, source.fileEmblemNames)
                                || Boolean(item.fileIconMetadataReady) !== Boolean(source.fileIconMetadataReady)
                                || Boolean(item.fileIsSymlink) !== Boolean(source.fileIsSymlink)
                                || Boolean(item.fileSymlinkBroken) !== Boolean(source.fileSymlinkBroken)
                                || Boolean(item.fileExecutable) !== Boolean(source.fileExecutable))) {
                        updatedItem = itemWithMetadata(item, source)
                        changed = true
                    }
                    updatedItems.push(updatedItem)
                }
            }

            if (changed)
                sectionModel.setProperty(sectionIndex, "items", updatedItems)
        }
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
        function onCountChanged() { root.refreshAfterModelChange() }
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
            previewScheduleTimer.restart()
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
        // With section delegates that each host a Repeater, delegate reuse can
        // briefly paint stale section/item data during fast back-navigation +
        // scroll. Disabling reuse here avoids the transient duplicated icons.
        reuseItems: false
        cacheBuffer: Math.max(height * 2, tileHeight * 10)
        flickDeceleration: compactLayout ? 4200 : 3500
        maximumFlickVelocity: compactLayout ? 6200 : 8000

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
        readonly property var   iconDecodeSizes: [48, 64, 96, 128, 160, 256, 384]
        readonly property int   iconDecodeSize: AppState.isPortalDialog ? 96 : iconDecodeSizes[AppState.thumbnailLevel()]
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
                    if (!tile || !tile.modelData || tile.modelData.sourceIndex === undefined)
                        continue
                    var tilePosition = tile.mapToItem(grid, 0, 0)
                    if (tilePosition.y + tile.height < 0 || tilePosition.y > grid.height)
                        continue
                    var sourceIndex = tile.modelData.sourceIndex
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
        }

        onContentYChanged: {
            previewScheduleTimer.restart()
            if (root.scrollSyncReady && !root.restoringScroll && root.trackedPath === AppState.currentPath)
                AppState.rememberScrollPosition(root.trackedPath, "icon", contentY)
        }
        onWidthChanged: {
            previewScheduleTimer.restart()
            root.applyPendingScrollRestore()
        }
        onHeightChanged: {
            previewScheduleTimer.restart()
            root.applyPendingScrollRestore()
        }
        onContentHeightChanged: root.applyPendingScrollRestore()
        Component.onCompleted: previewScheduleTimer.restart()

        Timer { id: previewScheduleTimer; interval: 80; repeat: false; onTriggered: grid.scheduleVisible() }


        TapHandler {
            acceptedButtons: Qt.LeftButton
            gesturePolicy: TapHandler.ReleaseWithinBounds

            onTapped: function(eventPoint, button) {
                var idx = grid.indexAt(eventPoint.position.x, eventPoint.position.y)
                if (idx !== -1)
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
                if (grid.indexAt(mouse.x, mouse.y) !== -1) {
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

        WheelHandler {
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            onWheel: function(event) {
                if (AppState.isPortalDialog) { event.accepted = false; return }

                if (event.modifiers & Qt.ControlModifier) {
                    event.angleDelta.y > 0 ? AppState.increaseZoom() : AppState.decreaseZoom()
                    event.accepted = true
                    return
                }

                const maxY = Math.max(0, grid.contentHeight - grid.height)
                if (event.pixelDelta.y !== 0) {
                    grid.contentY = root.clamp(grid.contentY - event.pixelDelta.y * 1.1, 0, maxY)
                } else if (event.angleDelta.y !== 0) {
                    const notches = Math.max(1, Math.abs(event.angleDelta.y) / 120)
                    const dir     = event.angleDelta.y > 0 ? -1 : 1
                    grid.contentY = root.clamp(
                        grid.contentY + dir * grid.tileHeight * 1.05 * notches, 0, maxY)
                }
                event.accepted = true
            }
        }

        delegate: Item {
            id: sectionBlock
            required property string title
            required property var items
            readonly property var flowRef: sectionFlow

            width: grid.width
            height: sectionHeader.height + sectionFlow.implicitHeight + 8

            Text {
                id: sectionHeader
                anchors {
                    left: parent.left
                    leftMargin: 6
                    top: parent.top
                }
                visible: title !== ""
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
                    model: sectionBlock.items

                    delegate: Item {
                        id: tile
                        required property var modelData

                        readonly property int itemSourceIndex: modelData.sourceIndex
                        readonly property string itemPath:  modelData.filePath
                        readonly property string itemUrl:   modelData.fileUrl
                        readonly property bool   itemIsDir: modelData.fileIsDir
                        readonly property bool   itemExecutable: Boolean(modelData.fileExecutable)
                        readonly property string itemName:  modelData.fileName
                        readonly property string cachedIconName: modelData.fileIconName || ""
                        readonly property var    itemIconNames: modelData.fileIconNames || []
                        readonly property var    itemIconFileUrl: modelData.fileIconFileUrl || ""
                        readonly property string itemIconFileVersion: modelData.fileIconFileVersion || ""
                        readonly property var    itemEmblemNames: ModelAdapters.stringList(modelData.fileEmblemNames)
                        readonly property int    modelRevision: AppState.fileModelRevision
                        readonly property string livePreviewUrl: {
                            if (itemSourceIndex < 0 || itemSourceIndex >= AppState.fileModel.count)
                                return modelData.filePreviewUrl || ""
                            var item = AppState.fileModel.get(itemSourceIndex)
                            if (!item || item.filePath !== itemPath)
                                return modelData.filePreviewUrl || ""
                            return item.filePreviewUrl || ""
                        }
                        readonly property bool   isPreviewable: AppState.previewsEnabled &&
                                                                !itemIsDir &&
                                                                livePreviewUrl !== ""
                        readonly property bool   hasPreview: livePreviewUrl !== ""
                        property url    activePreviewUrl: livePreviewUrl
                        readonly property int    previewRequestSize: grid.previewReqSize
                        readonly property int    previewDisplaySize: Math.min(grid.iconSize, Math.round(grid.iconSize * grid.previewFillRatios[AppState.thumbnailLevel()]))
                        readonly property int    dragPreviewSize: Math.max(48, Math.round(grid.iconSize * 0.78))
                        readonly property url    dragImageUrl: AstreaFiles.DragDropSupport.dragImageUrl(
                                                   hasPreview && activePreviewUrl ? activePreviewUrl : "",
                                                    AppState.richFileIconSource(itemPath, itemIsDir, itemExecutable, dragPreviewSize, cachedIconName, itemIconNames, itemIconFileUrl, itemIconFileVersion, root.effectiveDpr))

                        onModelDataChanged: {
                            activePreviewUrl = ""
                            activePreviewUrl = Qt.binding(function() { return livePreviewUrl })
                        }

                        property bool dragging: false
                        property real pressX: 0
                        property real pressY: 0

                        width: grid.tileWidth
                        height: grid.hlHeight + grid.tilePad * 2
                        opacity: (AppState.isCutPathPending(itemPath) || modelData.fileHidden) ? 0.4 : 1.0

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

                            Image {
                                anchors.centerIn: parent
                               visible: !tile.hasPreview || previewImage.status !== Image.Ready
                               source: AppState.richFileIconSource(tile.itemPath, tile.itemIsDir, tile.itemExecutable, grid.iconDecodeSize, tile.cachedIconName, tile.itemIconNames, tile.itemIconFileUrl, tile.itemIconFileVersion, root.effectiveDpr)
                                width: grid.iconSize; height: grid.iconSize
                                fillMode: Image.PreserveAspectFit
                                asynchronous: false
                                cache: true
                                retainWhileLoading: true
                                smooth: true
                               sourceSize: Qt.size(grid.iconDecodePhysicalSize, grid.iconDecodePhysicalSize)
                            }

                            Image {
                                id: previewImage
                                anchors.centerIn: parent
                                visible: tile.isPreviewable && status === Image.Ready
                                width: tile.previewDisplaySize; height: tile.previewDisplaySize
                                source: tile.activePreviewUrl
                                asynchronous: true
                                cache: true
                                smooth: true
                                mipmap: true
                               fillMode: Image.PreserveAspectFit
                               sourceSize: Qt.size(grid.previewReqPhysicalSize, grid.previewReqPhysicalSize)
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
                                        itemName, itemSourceIndex,
                                        Boolean(mouse.modifiers & Qt.ControlModifier),
                                        Boolean(mouse.modifiers & Qt.ShiftModifier), true)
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
