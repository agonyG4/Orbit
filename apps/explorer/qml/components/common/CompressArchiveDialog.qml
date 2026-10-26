import QtQuick 2.15
import QtQuick.Controls 2.15
import QtQuick.Effects
import QtQuick.Layouts 1.15
import "../.."
import Astrea.Components 1.0 as UI
import Astrea.I18n 1.0 as AstreaI18n

// macOS-style sheet for "Compress": one name, one format popup, one secondary description line.
// The owner calls openFor(), handles createRequested() and reports the outcome with reportStart().
// Every blocked state is explained inline instead of ignored. Built from Astrea SDK parts.
Dialog {
    id: dialog
    objectName: "compressArchiveDialog"

    property var sources: []
    property var capabilities: []
    property bool operationAvailable: true
    property string folderPath: ""
    property string baseName: ""
    property string format: ""
    property string startError: ""

    readonly property int sheetWidth: 400
    readonly property int sheetTop: 40
    readonly property int labelWidth: 64
    readonly property int controlRow: 32

    // Opaque sheet: the SDK window tokens are translucent in the transparent and frosted shell styles.
    readonly property color sheetColor: Qt.rgba(Theme.panel.r, Theme.panel.g, Theme.panel.b, 1)
    readonly property color sheetBorder: Theme.border
    readonly property bool lightSheet: UI.Theme.themeMode === 1
    readonly property color warningText: lightSheet ? "#a35200" : "#ffb340"
    readonly property color failureText: lightSheet ? "#b3261e" : "#ff6961"

    signal createRequested(var sources, string archiveName, string format)

    width: dialog.sheetWidth
    height: Math.min(implicitHeight, dialog.maxDialogHeight)
    // Top-centred like an attached sheet: slides down a few pixels as it fades in.
    x: Overlay.overlay ? Math.round((Overlay.overlay.width - dialog.width) / 2) : 0
    y: dialog.sheetTop
    readonly property real maxDialogHeight: (Overlay.overlay ? Overlay.overlay.height : 400) - dialog.sheetTop - 16
    modal: true
    dim: true
    focus: true
    padding: 16
    closePolicy: Popup.CloseOnEscape
    onClosed: startError = ""

    enter: Transition {
        NumberAnimation { property: "y"; from: dialog.sheetTop - 12; to: dialog.sheetTop; duration: 180; easing.type: Easing.OutCubic }
        NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 180; easing.type: Easing.OutCubic }
    }
    exit: Transition {
        NumberAnimation { property: "opacity"; from: 1; to: 0; duration: 120; easing.type: Easing.InCubic }
    }

    // Dimmed backdrop makes the sheet read as modal.
    Overlay.modal: Rectangle {
        color: "#66000000"
    }

    // Soft drop shadow from stacked translucent rounds, then the opaque panel on top.
    // A layer effect here dropped the panel in offscreen rendering, so it is avoided on purpose.
    background: Item {
        Rectangle {
            x: -10; y: -4; width: parent.width + 20; height: parent.height + 18
            radius: UI.Theme.cornerRadiusLarge + 10
            color: "#0c000000"
        }
        Rectangle {
            x: -5; y: -2; width: parent.width + 10; height: parent.height + 10
            radius: UI.Theme.cornerRadiusLarge + 5
            color: "#16000000"
        }
        Rectangle {
            objectName: "sheetPanel"
            anchors.fill: parent
            radius: UI.Theme.cornerRadiusLarge
            color: dialog.sheetColor
            border.color: dialog.sheetBorder
            border.width: 1
        }
    }

    function t(key, fallback) {
        var messages = AstreaI18n.I18n.messages
        return (messages && messages[key]) || fallback
    }

    function isValidStem(value) {
        return value !== "" && value !== "." && value !== ".."
            && value.indexOf("/") < 0 && value.indexOf("\\") < 0
    }

    function preferredFormat(list) {
        var first = ""
        for (var i = 0; i < list.length; ++i) {
            if (list[i].createSupported !== true)
                continue
            if (list[i].id === "zip")
                return "zip"
            if (first === "")
                first = list[i].id
        }
        return first
    }

    // Plain-language trade-off per backend format id. Unknown ids get no description.
    function formatDescription(id) {
        if (id === "zip")
            return dialog.t("apps.explorer.components.common.compress_archive_dialog.format.zip.description", "Compatible with all operating systems")
        if (id === "7z")
            return dialog.t("apps.explorer.components.common.compress_archive_dialog.format.7z.description", "Smaller archives, but must be installed on Windows and Mac")
        if (id === "tar.xz")
            return dialog.t("apps.explorer.components.common.compress_archive_dialog.format.tar.xz.description", "Smaller archives, but Linux and Mac only")
        if (id === "tar.zst")
            return dialog.t("apps.explorer.components.common.compress_archive_dialog.format.tar.zst.description", "Fast and compact, mainly for Linux")
        if (id === "tar.gz")
            return dialog.t("apps.explorer.components.common.compress_archive_dialog.format.tar.gz.description", "Compatible with most Linux and Mac systems")
        if (id === "tar")
            return dialog.t("apps.explorer.components.common.compress_archive_dialog.format.tar.description", "No compression, Linux and Mac only")
        return ""
    }

    // Only formats the backend can create. Order follows the backend catalog, zip first by default.
    readonly property var formatChoices: {
        var result = []
        for (var i = 0; i < dialog.capabilities.length; ++i) {
            var capability = dialog.capabilities[i]
            if (capability.createSupported !== true)
                continue
            result.push({
                id: capability.id,
                label: capability.label,
                extension: capability.extension,
                description: dialog.formatDescription(capability.id)
            })
        }
        return result
    }

    // Popup labels, e.g. "ZIP (.zip)".
    readonly property var formatLabels: {
        var result = []
        for (var i = 0; i < dialog.formatChoices.length; ++i)
            result.push(dialog.formatChoices[i].label + " (." + dialog.formatChoices[i].extension + ")")
        return result
    }

    readonly property int formatIndex: {
        for (var i = 0; i < dialog.formatChoices.length; ++i) {
            if (dialog.formatChoices[i].id === dialog.format)
                return i
        }
        return -1
    }

    readonly property var selectedChoice: formatIndex >= 0 ? dialog.formatChoices[formatIndex] : null
    readonly property string selectedDescription: selectedChoice !== null ? selectedChoice.description : ""

    readonly property string firstSource: dialog.sources.length > 0 ? String(dialog.sources[0]) : ""
    readonly property string sourceName: dialog.sources.length === 1
        ? dialog.firstSource.split("/").pop()
        : ""
    readonly property string titleText: dialog.sources.length === 1
        ? dialog.t("apps.explorer.components.common.compress_archive_dialog.title_one", "Compress “%1”").replace("%1", dialog.sourceName)
        : dialog.t("apps.explorer.components.common.compress_archive_dialog.title_many", "Compress %1 items").replace("%1", dialog.sources.length)
    readonly property string iconSource: dialog.firstSource === ""
        ? ""
        : AppState.fileIconSource(dialog.firstSource, false, false, 40, "package-x-generic", 1.0)

    // The stem helper strips archive extensions, so "x.zip" with 7z becomes "x.7z".
    readonly property string stem: AppState.canonicalArchiveStem(String(dialog.baseName || "").trim())
    readonly property string outputName: dialog.selectedChoice !== null && dialog.isValidStem(dialog.stem)
        ? dialog.stem + "." + dialog.selectedChoice.extension
        : ""
    readonly property string outputPath: dialog.outputName === "" || dialog.folderPath === ""
        ? ""
        : dialog.folderPath.replace(/\/+$/, "") + "/" + dialog.outputName
    readonly property bool outputExists: dialog.outputPath !== "" && AppState.pathExists(dialog.outputPath)

    readonly property string blockReason: {
        if (!dialog.operationAvailable)
            return dialog.t("apps.explorer.components.common.compress_archive_dialog.reason.busy", "Another file operation is running. Create will be available when it finishes.")
        if (dialog.formatChoices.length === 0)
            return dialog.t("apps.explorer.components.common.compress_archive_dialog.reason.no_formats", "No archive formats are available on this system.")
        var typed = String(dialog.baseName || "").trim()
        if (typed === "")
            return dialog.t("apps.explorer.components.common.compress_archive_dialog.reason.empty_name", "Enter a name for the archive.")
        // Check the typed text too: the stem helper may drop a path prefix such as "a/".
        if (!dialog.isValidStem(typed) || !dialog.isValidStem(dialog.stem))
            return dialog.t("apps.explorer.components.common.compress_archive_dialog.reason.invalid_name", "The name cannot contain / or \\ characters.")
        if (dialog.outputExists)
            return dialog.t("apps.explorer.components.common.compress_archive_dialog.reason.exists", "A file named “%1” already exists in this folder.").replace("%1", dialog.outputName)
        if (dialog.folderPath === "")
            return dialog.t("apps.explorer.components.common.compress_archive_dialog.reason.no_folder", "Open a folder before creating an archive.")
        return ""
    }

    readonly property bool canCreate: dialog.blockReason === ""
        && dialog.selectedChoice !== null
        && dialog.sources.length > 0
    readonly property string reasonText: dialog.startError !== "" ? dialog.startError : dialog.blockReason
    readonly property bool reasonIsFailure: dialog.startError !== ""

    function openFor(sourcePaths, folder, availableCapabilities) {
        dialog.sources = sourcePaths
        dialog.folderPath = folder
        dialog.capabilities = availableCapabilities
        dialog.format = dialog.preferredFormat(availableCapabilities)
        var defaultName = sourcePaths.length === 1
            ? AppState.canonicalArchiveStem(String(sourcePaths[0]).split("/").pop())
            : dialog.t("apps.explorer.components.common.compress_archive_dialog.text.default_name", "Archive")
        dialog.baseName = defaultName
        nameField.text = defaultName
        dialog.startError = ""
        dialog.open()
        Qt.callLater(function() { nameField.focusField(true) })
    }

    function submit() {
        if (!dialog.canCreate)
            return
        dialog.createRequested(dialog.sources, dialog.stem, dialog.selectedChoice.id)
    }

    // Closes on success; otherwise keeps the sheet open and says why the start was refused.
    function reportStart(started) {
        if (started)
            dialog.close()
        else
            dialog.startError = dialog.t("apps.explorer.components.common.compress_archive_dialog.reason.start_failed", "The archive could not be started. Try again in a moment.")
    }

    contentItem: ColumnLayout {
        spacing: 14

        // Header: icon, bold title, one secondary line.
        RowLayout {
            Layout.fillWidth: true
            spacing: 12

            Image {
                visible: dialog.iconSource !== ""
                source: dialog.iconSource
                Layout.preferredWidth: 40
                Layout.preferredHeight: 40
                sourceSize: Qt.size(40, 40)
                fillMode: Image.PreserveAspectFit
                smooth: true
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2

                UI.TextLabel {
                    Layout.fillWidth: true
                    text: dialog.titleText
                    textColor: UI.Theme.textPrimary
                    font.pixelSize: UI.Theme.fontSizeLarge
                    font.weight: UI.Theme.fontWeightDemiBold
                    elide: Text.ElideMiddle
                }

                UI.TextLabel {
                    Layout.fillWidth: true
                    text: dialog.t("apps.explorer.components.common.compress_archive_dialog.subtitle", "Choose a name and format for the archive.")
                    textColor: UI.Theme.textSecondary
                    font.pixelSize: UI.Theme.fontSizeSmall
                    wrapMode: Text.WordWrap
                }
            }
        }

        // Form: right-aligned labels on the same row as their controls, macOS style.
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 10

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                UI.TextLabel {
                    Layout.preferredWidth: dialog.labelWidth
                    horizontalAlignment: Text.AlignRight
                    text: dialog.t("apps.explorer.components.common.compress_archive_dialog.label.name", "Name:")
                    textColor: UI.Theme.textPrimary
                    font.pixelSize: UI.Theme.fontSizeNormal
                }

                UI.SearchField {
                    id: nameField
                    Layout.fillWidth: true
                    Layout.preferredHeight: dialog.controlRow
                    controlHeight: dialog.controlRow
                    showSearchIcon: false
                    showClearButton: false
                    clearOnEscape: false
                    selectAllOnFocus: true
                    onTextEdited: function(value) {
                        dialog.baseName = value
                        dialog.startError = ""
                    }
                    onAccepted: dialog.submit()
                    onEscapePressed: dialog.close()
                }

                UI.TextLabel {
                    visible: dialog.outputName !== ""
                    text: dialog.selectedChoice !== null ? "." + dialog.selectedChoice.extension : ""
                    textColor: UI.Theme.textSecondary
                    font.pixelSize: UI.Theme.fontSizeNormal
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                UI.TextLabel {
                    Layout.preferredWidth: dialog.labelWidth
                    horizontalAlignment: Text.AlignRight
                    text: dialog.t("apps.explorer.components.common.compress_archive_dialog.label.format", "Format:")
                    textColor: UI.Theme.textPrimary
                    font.pixelSize: UI.Theme.fontSizeNormal
                }

                UI.SelectButton {
                    id: formatPopup
                    Layout.fillWidth: true
                    Layout.preferredHeight: dialog.controlRow
                    label: dialog.formatIndex >= 0 ? dialog.formatLabels[dialog.formatIndex] : ""
                    options: dialog.formatLabels
                    selectedIndex: dialog.formatIndex
                    onSelected: function(index) {
                        if (index >= 0 && index < dialog.formatChoices.length)
                            dialog.format = dialog.formatChoices[index].id
                    }
                }
            }

            // One secondary line for the selected format, aligned with the controls.
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                visible: dialog.selectedDescription !== ""

                Item {
                    Layout.preferredWidth: dialog.labelWidth
                }

                UI.TextLabel {
                    Layout.fillWidth: true
                    text: dialog.selectedDescription
                    textColor: UI.Theme.textSecondary
                    font.pixelSize: UI.Theme.fontSizeSmall
                    wrapMode: Text.WordWrap
                }
            }
        }

        // Inline reason: only when Compress is blocked or the start was refused.
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            visible: dialog.reasonText !== ""

            Item {
                Layout.preferredWidth: dialog.labelWidth
            }

            UI.TextLabel {
                Layout.fillWidth: true
                text: dialog.reasonText
                textColor: dialog.reasonIsFailure ? dialog.failureText : dialog.warningText
                font.pixelSize: UI.Theme.fontSizeSmall
                wrapMode: Text.WordWrap
            }
        }

        // Buttons: equal heights, 8px gap, Cancel as a bordered capsule, Compress as the default action.
        RowLayout {
            Layout.fillWidth: true
            spacing: 8

            Item {
                Layout.fillWidth: true
            }

            Rectangle {
                Layout.preferredWidth: 96
                Layout.preferredHeight: dialog.controlRow
                radius: UI.Theme.controlRadius
                color: dialog.sheetColor
                border.color: dialog.sheetBorder
                border.width: 1

                UI.Button {
                    anchors.fill: parent
                    flat: true
                    controlWidth: parent.width
                    controlHeight: parent.height
                    label: dialog.t("apps.explorer.components.common.file_context_menu.label.cancelar", "Cancel")
                    onClicked: dialog.close()
                }
            }

            UI.Button {
                Layout.preferredWidth: 96
                Layout.preferredHeight: dialog.controlRow
                controlWidth: 96
                controlHeight: dialog.controlRow
                primary: true
                label: dialog.t("apps.explorer.components.common.file_context_menu.label.compactar", "Compress")
                enabled: dialog.canCreate
                onClicked: dialog.submit()
            }
        }
    }
}
