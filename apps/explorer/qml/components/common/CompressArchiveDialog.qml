import QtQuick 2.15
import QtQuick.Controls 2.15
import QtQuick.Layouts 1.15
import "../.."
import Astrea.Components 1.0 as UI
import Astrea.I18n 1.0 as AstreaI18n

// "Create archive" dialog in the spirit of Nautilus: one name, one format list with
// plain-language trade-offs, and one primary action. Built from Astrea SDK parts.
// The owner calls openFor(), handles createRequested() and reports the outcome with
// reportStart(). Every blocked state is explained in the dialog instead of ignored.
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

    signal createRequested(var sources, string archiveName, string format)

    width: 440
    // Fit the window: never taller than the overlay minus a 16px margin on each side.
    readonly property real maxDialogHeight: (Overlay.overlay ? Overlay.overlay.height : 400) - 32
    height: Math.min(implicitHeight, dialog.maxDialogHeight)
    anchors.centerIn: Overlay.overlay
    modal: true
    dim: true
    focus: true
    padding: 20
    closePolicy: Popup.CloseOnEscape
    onClosed: startError = ""

    background: Rectangle {
        radius: UI.Theme.cornerRadiusLarge
        color: UI.Theme.windowBackground
        border.color: UI.Theme.windowBorder
        border.width: 1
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

    readonly property var selectedChoice: {
        for (var i = 0; i < dialog.formatChoices.length; ++i) {
            if (dialog.formatChoices[i].id === dialog.format)
                return dialog.formatChoices[i]
        }
        return null
    }

    // A typed archive extension is replaced by the chosen format's extension, so "x.zip" with 7z gives "x.7z".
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
            return dialog.t("apps.explorer.components.common.compress_archive_dialog.reason.exists", "A file named %1 already exists in this folder.").replace("%1", dialog.outputName)
        if (dialog.folderPath === "")
            return dialog.t("apps.explorer.components.common.compress_archive_dialog.reason.no_folder", "Open a folder before creating an archive.")
        return ""
    }

    readonly property bool canCreate: dialog.blockReason === ""
        && dialog.selectedChoice !== null
        && dialog.sources.length > 0
    readonly property string reasonText: dialog.startError !== "" ? dialog.startError : dialog.blockReason
    readonly property string sourceSummary: dialog.sources.length === 1
        ? String(dialog.sources[0]).split("/").pop()
        : dialog.t("apps.explorer.components.common.compress_archive_dialog.text.items", "%1 items").replace("%1", dialog.sources.length)
    readonly property string outputLine: dialog.outputName === ""
        ? ""
        : dialog.t("apps.explorer.components.common.compress_archive_dialog.text.output", "Output: %1").replace("%1", dialog.outputName)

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

    // Closes on success; otherwise keeps the dialog open and says why the start was refused.
    function reportStart(started) {
        if (started)
            dialog.close()
        else
            dialog.startError = dialog.t("apps.explorer.components.common.compress_archive_dialog.reason.start_failed", "The archive could not be started. Try again in a moment.")
    }

    contentItem: ColumnLayout {
        spacing: 10

        UI.TextLabel {
            Layout.fillWidth: true
            text: dialog.t("apps.explorer.components.common.compress_archive_dialog.title", "Create archive")
            font.pixelSize: UI.Theme.fontSizeLarge
            font.weight: UI.Theme.fontWeightDemiBold
        }

        UI.TextLabel {
            Layout.fillWidth: true
            text: dialog.sourceSummary
            textColor: UI.Theme.textTertiary
            font.pixelSize: UI.Theme.fontSizeSmall
            elide: Text.ElideMiddle
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 6

            UI.TextLabel {
                text: dialog.t("apps.explorer.components.common.compress_archive_dialog.text.name", "Archive name")
                textColor: UI.Theme.textTertiary
                font.pixelSize: UI.Theme.fontSizeSmall
            }

            UI.SearchField {
                id: nameField
                Layout.fillWidth: true
                controlHeight: 38
                placeholderText: dialog.t("apps.explorer.components.common.compress_archive_dialog.text.name", "Archive name")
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
                Layout.fillWidth: true
                visible: dialog.outputLine !== ""
                text: dialog.outputLine
                textColor: UI.Theme.textSecondary
                font.pixelSize: UI.Theme.fontSizeSmall
                elide: Text.ElideMiddle
            }
        }

        // Only this list scrolls; the name, output, reason and buttons always stay visible.
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 0
            spacing: 6

            UI.TextLabel {
                text: dialog.t("apps.explorer.components.common.compress_archive_dialog.text.format", "Format")
                textColor: UI.Theme.textTertiary
                font.pixelSize: UI.Theme.fontSizeSmall
            }

            Flickable {
                id: formatScroll
                objectName: "compressFormatList"
                Layout.fillWidth: true
                Layout.fillHeight: true
                // Preferred up to 200px so the dialog grows toward the window limit; the list gets the rest.
                Layout.preferredHeight: Math.min(formatCard.implicitHeight, 200)
                Layout.minimumHeight: 0
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                contentWidth: width
                contentHeight: formatCard.implicitHeight

                UI.FormCard {
                    id: formatCard
                    width: formatScroll.width
                    height: formatCard.implicitHeight

                    Repeater {
                        model: dialog.formatChoices

                        delegate: UI.SettingRow {
                            id: choiceRow
                            readonly property bool chosen: modelData.id === dialog.format

                            // Compact row: the SDK row sizes itself, so the layout preferred height sets the density.
                            Layout.preferredHeight: 46
                            label: modelData.label + " (." + modelData.extension + ")"
                            sublabel: modelData.description
                            isLast: index === dialog.formatChoices.length - 1
                            clickable: true
                            controlBlocksRowClick: false
                            onClicked: dialog.format = modelData.id

                            Rectangle {
                                width: 16
                                height: 16
                                radius: 8
                                color: "transparent"
                                border.width: 2
                                border.color: choiceRow.chosen ? UI.Theme.accent : UI.Theme.textTertiary

                                Rectangle {
                                    anchors.centerIn: parent
                                    width: 8
                                    height: 8
                                    radius: 4
                                    color: UI.Theme.accent
                                    visible: choiceRow.chosen
                                }
                            }
                        }
                    }
                }
            }
        }

        UI.TextLabel {
            Layout.fillWidth: true
            visible: dialog.reasonText !== ""
            text: dialog.reasonText
            textColor: UI.Theme.errorColor
            font.pixelSize: UI.Theme.fontSizeSmall
            wrapMode: Text.WordWrap
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 10

            Item {
                Layout.fillWidth: true
            }

            UI.Button {
                label: dialog.t("apps.explorer.components.common.file_context_menu.label.cancelar", "Cancel")
                flat: true
                controlHeight: 34
                onClicked: dialog.close()
            }

            UI.Button {
                label: dialog.t("apps.explorer.components.common.file_context_menu.label.criar", "Create")
                primary: true
                controlHeight: 34
                enabled: dialog.canCreate
                onClicked: dialog.submit()
            }
        }
    }
}
