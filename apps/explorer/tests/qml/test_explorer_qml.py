import unittest
from pathlib import Path
import os
import re
import shutil
import subprocess


EXPLORER_ROOT = Path(__file__).resolve().parents[2]
REPO_ROOT = Path(__file__).resolve().parents[4]
APP_ROOT = EXPLORER_ROOT / "qml"
FILES_MODULE_ROOT = REPO_ROOT / "shared" / "qml" / "Astrea" / "Files"


class ExplorerQmlFeatureRemovalTests(unittest.TestCase):
    def test_properties_use_shared_async_directory_metrics_state(self):
        app_state = (APP_ROOT / "AppState.qml").read_text(encoding="utf-8")
        context_menu = (
            APP_ROOT / "components" / "common" / "FileContextMenu.qml"
        ).read_text(encoding="utf-8")
        sidebar = (
            APP_ROOT / "components" / "layout" / "Sidebar.qml"
        ).read_text(encoding="utf-8")
        metrics_presentation = (
            APP_ROOT / "state" / "DirectoryMetricsProperties.js"
        ).read_text(encoding="utf-8")
        file_list = (
            APP_ROOT / "components" / "views" / "FileListView.qml"
        ).read_text(encoding="utf-8")
        preview = (
            APP_ROOT / "components" / "layout" / "PreviewPanel.qml"
        ).read_text(encoding="utf-8")

        self.assertIn("requestDirectoryMetrics", app_state)
        self.assertIn("cancelDirectoryMetrics", app_state)
        self.assertIn("signal directoryMetricsUpdated", app_state)
        self.assertIn("signal directoryMetricsSuperseded", app_state)
        for source in [context_menu, sidebar]:
            self.assertIn("AppState.requestDirectoryMetrics", source)
            self.assertIn("AppState.cancelDirectoryMetrics", source)
            self.assertIn("onDirectoryMetricsUpdated", source)
            self.assertIn("onDirectoryMetricsSuperseded", source)
            self.assertNotIn("targetPaths[0]", source)
        for key in [
            "apps.explorer.properties.text.calculating",
            "apps.explorer.properties.text.at_least",
            "apps.explorer.properties.text.metrics_replaced",
        ]:
            self.assertIn(key, metrics_presentation)
        self.assertIn("DirectoryMetricsProperties", context_menu)
        self.assertIn("DirectoryMetricsProperties", sidebar)

        self.assertIn("sizeKnown", context_menu)
        self.assertIn("sizeKnown", sidebar)
        self.assertIn("fileSize", file_list)
        self.assertIn("itemIsDir ?", file_list)
        self.assertIn("selectedIsDir ?", preview)
        self.assertNotIn("requestDirectoryMetrics", file_list)
        self.assertNotIn("requestDirectoryMetrics", preview)

    def test_properties_keep_basic_files_immediate_and_folder_size_unknown(self):
        utility = (
            EXPLORER_ROOT / "backend" / "src" / "utility.rs"
        ).read_text(encoding="utf-8")
        context_menu = (
            APP_ROOT / "components" / "common" / "FileContextMenu.qml"
        ).read_text(encoding="utf-8")
        sidebar = (
            APP_ROOT / "components" / "layout" / "Sidebar.qml"
        ).read_text(encoding="utf-8")

        self.assertIn("sizeKnown", utility)
        self.assertIn("containsKnown", utility)
        self.assertIn("data.sizeKnown !== false", context_menu)
        self.assertIn("data.sizeKnown !== false", sidebar)
        self.assertIn("propertiesWin.metricsRequestId", context_menu)
        self.assertIn("sidebarProperties.metricsRequestId", sidebar)
        self.assertIn("metricsRequestId === 0", context_menu)
        self.assertIn("metricsRequestId === 0", sidebar)

    def test_preview_state_converts_nested_icon_model_before_native_call(self):
        qml6 = shutil.which("qml6")
        if qml6 is None:
            self.skipTest("qml6 is unavailable")

        fixture = Path(__file__).with_name("preview_state_icon_model.qml")
        environment = os.environ.copy()
        environment["QT_QPA_PLATFORM"] = "offscreen"
        result = subprocess.run(
            [qml6, str(fixture)],
            capture_output=True,
            text=True,
            env=environment,
            timeout=10,
        )
        self.assertEqual(
            result.returncode,
            0,
            result.stdout + result.stderr,
        )

    def test_nested_model_adapters_and_metadata_hydration_runtime(self):
        qml6 = shutil.which("qml6")
        if qml6 is None:
            self.skipTest("qml6 is unavailable")

        fixture = Path(__file__).with_name("model_adapters_nested.qml")
        environment = os.environ.copy()
        environment["QT_QPA_PLATFORM"] = "offscreen"
        result = subprocess.run(
            [qml6, str(fixture)],
            capture_output=True,
            text=True,
            env=environment,
            timeout=10,
        )
        self.assertEqual(
            result.returncode,
            0,
            result.stdout + result.stderr,
        )

    def test_drag_drop_paths_merge_mime_formats_without_path_injection(self):
        qml6 = shutil.which("qml6")
        if qml6 is None:
            self.skipTest("qml6 is unavailable")

        fixture = Path(__file__).with_name("drag_drop_paths.qml")
        environment = os.environ.copy()
        environment["QT_QPA_PLATFORM"] = "offscreen"
        result = subprocess.run(
            [qml6, "-I", str(REPO_ROOT / "shared" / "qml"), str(fixture)],
            capture_output=True,
            text=True,
            env=environment,
            timeout=10,
        )
        self.assertEqual(
            result.returncode,
            0,
            result.stdout + result.stderr,
        )

    def test_directory_metrics_properties_runtime_lifecycle(self):
        qml6 = shutil.which("qml6")
        if qml6 is None:
            self.skipTest("qml6 is unavailable")

        fixture = Path(__file__).with_name("directory_metrics_properties.qml")
        environment = os.environ.copy()
        environment["QT_QPA_PLATFORM"] = "offscreen"
        result = subprocess.run(
            [qml6, str(fixture)],
            capture_output=True,
            text=True,
            env=environment,
            timeout=10,
        )
        self.assertEqual(
            result.returncode,
            0,
            result.stdout + result.stderr,
        )

    def test_visual_metadata_paths_use_representation_adapters(self):
        adapter = APP_ROOT / "utils" / "ModelAdapters.js"
        list_view = (APP_ROOT / "components" / "views" / "FileListView.qml").read_text(
            encoding="utf-8"
        )
        icon_view = (APP_ROOT / "components" / "views" / "FileIconView.qml").read_text(
            encoding="utf-8"
        )
        preview_state = (APP_ROOT / "state" / "PreviewState.qml").read_text(
            encoding="utf-8"
        )

        self.assertTrue(adapter.exists())
        self.assertIn("ModelAdapters.stringListEquals", list_view)
        self.assertIn("ModelAdapters.stringList", list_view)
        self.assertIn("ModelAdapters.stringList", icon_view)
        self.assertIn("ModelAdapters.listCount", icon_view)
        self.assertIn("ModelAdapters.listAt", icon_view)
        self.assertIn("ModelAdapters.stringList", preview_state)
        self.assertNotIn("stringListFromModel", preview_state)

        for source in [list_view, icon_view, preview_state]:
            with self.subTest(source=source[:32]):
                self.assertNotIn("dynamicRoles: true", source)
        for forbidden in [
            r"JSON\.stringify\([^)]*fileIconNames",
            r"JSON\.stringify\([^)]*fileEmblemNames",
            r"\bitemEmblemNames\s*\.\s*length",
            r"\bitemEmblemNames\s*\[\s*index\s*\]",
            r"\bitems\s*\.\s*length",
            r"\bitems\s*\[\s*i\s*\]",
        ]:
            with self.subTest(forbidden=forbidden):
                self.assertNotRegex(list_view + "\n" + icon_view, forbidden)

    def test_quicklook_is_not_wired_in_main_app_state_or_preview_state(self):
        sources = {
            "Main.qml": APP_ROOT / "Main.qml",
            "AppState.qml": APP_ROOT / "AppState.qml",
            "state/PreviewState.qml": APP_ROOT / "state/PreviewState.qml",
        }
        combined = "\n".join(path.read_text(encoding="utf-8") for path in sources.values())

        for forbidden in [
            "openQuickLook",
            "syncQuickLookSelection",
            "quickLook",
            "quicklook",
            "explorer-quicklook",
            "ASTREA_QUICKLOOK",
        ]:
            with self.subTest(forbidden=forbidden):
                self.assertNotIn(forbidden, combined)


class ExplorerQmlShortcutWiringTests(unittest.TestCase):
    def test_main_qml_routes_clipboard_shortcuts_through_actions(self):
        main_qml = (APP_ROOT / "Main.qml").read_text(encoding="utf-8")

        self.assertIn("id: explorerCopyAction", main_qml)
        self.assertIn("id: explorerCutAction", main_qml)
        self.assertIn("id: explorerPasteAction", main_qml)
        self.assertIn("shortcut: StandardKey.Copy", main_qml)
        self.assertIn("shortcut: StandardKey.Cut", main_qml)
        self.assertIn("shortcut: StandardKey.Paste", main_qml)
        self.assertIn("fileClipboardShortcutAllowed", main_qml)


class ExplorerRecentPersistenceTests(unittest.TestCase):
    def test_native_runtime_owns_recent_load_and_recording(self):
        app_state = (APP_ROOT / "AppState.qml").read_text(encoding="utf-8")

        self.assertIn("import Astrea.Explorer.Native 1.0", app_state)
        self.assertIn("readonly property QtObject nativeAppState: NativeAppState", app_state)
        self.assertIn("nativeAppState.loadRecent()", app_state)
        self.assertIn("nativeAppState.recordRecentAccess", app_state)
        for retired in [
            "nativeCapabilityAvailable",
            "nativeAdapterReady",
            "nativeNavigationActive",
            "LegacyAppStateAdapter",
            "NativeAppStateAdapter",
            "nativeAppStateLoader",
        ]:
            with self.subTest(retired=retired):
                self.assertNotIn(retired, app_state)

    def test_recent_state_compatibility_object_is_retired(self):
        app_state = (APP_ROOT / "AppState.qml").read_text(encoding="utf-8")

        self.assertFalse((APP_ROOT / "state" / "RecentState.qml").exists())
        self.assertNotIn("StateModules.RecentState", app_state)
        self.assertNotIn("recentModelItems", app_state)

    def test_native_boundary_has_no_runtime_selection_marker(self):
        app_state = (APP_ROOT / "AppState.qml").read_text(encoding="utf-8")
        native_source = (EXPLORER_ROOT / "src" / "explorer_application.cpp").read_text(
            encoding="utf-8"
        )

        for retired in [
            "astreaNativeAppStateAvailable",
            "nativeCapabilityAvailable",
            "nativeAdapterReady",
            "nativeNavigationActive",
            "legacyProcessExecutionEnabled",
            "ASTREA_EXPLORER_NATIVE_RUNTIME",
            "ASTREA_NATIVE_AVAILABLE",
            "ASTREA_USE_NATIVE",
        ]:
            with self.subTest(retired=retired):
                self.assertNotIn(retired, app_state)
                self.assertNotIn(retired, native_source)

    def test_focus_file_surface_targets_content_item(self):
        main_qml = (APP_ROOT / "Main.qml").read_text(encoding="utf-8")

        self.assertIn("function focusFileSurface()", main_qml)
        self.assertIn("contentItem.forceActiveFocus", main_qml)
        self.assertNotIn("\n        forceActiveFocus()\n", main_qml)

    def test_archive_compatibility_surface_is_native_only(self):
        file_ops_qml = (APP_ROOT / "state" / "FileOperationsState.qml").read_text(encoding="utf-8")

        self.assertIn("function startArchiveExtraction", file_ops_qml)
        self.assertIn("bridge.startArchiveExtraction", file_ops_qml)
        self.assertIn("bridge.startArchiveExtractionAuto", file_ops_qml)
        self.assertNotIn("Quickshell", file_ops_qml)
        self.assertNotIn("Process", file_ops_qml)

    def test_archive_cancel_uses_the_shared_progress_card_affordance(self):
        main_qml = (APP_ROOT / "Main.qml").read_text(encoding="utf-8")
        progress_card = (
            APP_ROOT.parents[2] / "shared" / "qml" / "Astrea" / "Components" / "feedback" / "ProgressCard.qml"
        ).read_text(encoding="utf-8")

        self.assertIn("onCancelRequested: AppState.cancelArchiveOperation()", main_qml)
        self.assertNotIn('text: "Cancel"', main_qml)
        self.assertIn("property bool cancelable: false", progress_card)
        self.assertIn("signal cancelRequested()", progress_card)
        self.assertIn("Components.Button {", progress_card)

    def test_archive_progress_surface_remains_available_to_main(self):
        file_ops_qml = (APP_ROOT / "state" / "FileOperationsState.qml").read_text(encoding="utf-8")

        self.assertIn("archiveExtractionRunning", file_ops_qml)
        self.assertIn("archiveExtractionProgress", file_ops_qml)
        self.assertIn("archiveExtractionError", file_ops_qml)

    def test_operation_progress_uses_presenter_for_priority_and_lifecycle(self):
        main_qml = (APP_ROOT / "Main.qml").read_text(encoding="utf-8")
        presenter_qml = (APP_ROOT / "components" / "common" / "OperationProgressPresenter.qml").read_text(encoding="utf-8")

        self.assertIn("CommonComponents.OperationProgressPresenter", main_qml)
        self.assertIn("operationState: AppState.fileOps", main_qml)
        self.assertIn("visible: operationProgressPresenter.cardVisible", main_qml)
        self.assertIn("opacity: operationProgressPresenter.cardOpacity", main_qml)
        self.assertIn('phase: "hidden"', presenter_qml)
        self.assertIn('phase = "fading"', presenter_qml)
        self.assertIn("if (_snapshotValue(_latestArchiveSnapshot, \"running\", false))", presenter_qml)
        self.assertIn("property int minimumRunningDisplayMs: 500", presenter_qml)
        self.assertIn("_pendingTerminalSnapshot", presenter_qml)


class ExplorerCompressDialogContractTests(unittest.TestCase):
    DIALOG = "components/common/CompressArchiveDialog.qml"

    def test_dialog_is_built_from_astrea_sdk_parts(self):
        dialog = (APP_ROOT / self.DIALOG).read_text(encoding="utf-8")

        self.assertIn('import Astrea.Components 1.0 as UI', dialog)
        for component in ("UI.Theme", "UI.TextLabel", "UI.SearchField", "UI.SelectButton", "UI.Button"):
            with self.subTest(component=component):
                self.assertIn(component, dialog)
        # Raw Qt Quick Controls inputs and the old profile dropdown must not come back.
        self.assertNotIn("ComboBox", dialog)
        self.assertNotIn("TextField {", dialog)
        self.assertNotIn("profile", dialog.lower())

    def test_dialog_explains_blocked_create_and_handles_keys(self):
        dialog = (APP_ROOT / self.DIALOG).read_text(encoding="utf-8")

        self.assertIn("readonly property string blockReason", dialog)
        self.assertIn("readonly property bool canCreate", dialog)
        self.assertIn("enabled: dialog.canCreate", dialog)
        self.assertIn("outputExists", dialog)
        self.assertIn('AppState.pathExists(dialog.outputPath)', dialog)
        self.assertIn("onAccepted: dialog.submit()", dialog)
        self.assertIn("onEscapePressed: dialog.close()", dialog)
        self.assertIn("clearOnEscape: false", dialog)
        self.assertIn("function reportStart(started)", dialog)
        self.assertIn("could not be started", dialog)
        # Compact fit: the sheet is bounded to the window and nothing in it scrolls.
        self.assertIn("height: Math.min(implicitHeight, dialog.maxDialogHeight)", dialog)
        self.assertNotIn("Flickable", dialog)
        self.assertNotIn("FormCard", dialog)
        self.assertNotIn("RadioButton", dialog)

    def test_sheet_is_opaque_modal_and_top_anchored(self):
        dialog = (APP_ROOT / self.DIALOG).read_text(encoding="utf-8")

        # The SDK window tokens are translucent in transparent/frosted shell styles: the panel must use an opaque colour.
        self.assertIn("Qt.rgba(Theme.panel.r, Theme.panel.g, Theme.panel.b, 1)", dialog)
        self.assertIn('objectName: "sheetPanel"', dialog)
        self.assertIn("color: dialog.sheetColor", dialog)
        self.assertNotIn("layer.effect", dialog)
        # Modal dim behind the sheet, and a sheet that slides in from the top.
        self.assertIn("Overlay.modal: Rectangle {", dialog)
        self.assertIn('color: "#66000000"', dialog)
        self.assertIn("y: dialog.sheetTop", dialog)
        self.assertIn("duration: 180", dialog)

    def test_format_is_a_popup_button_with_one_description_line(self):
        dialog = (APP_ROOT / self.DIALOG).read_text(encoding="utf-8")

        self.assertIn("UI.SelectButton {", dialog)
        self.assertIn("options: dialog.formatLabels", dialog)
        self.assertIn("selectedDescription", dialog)

    def test_dialog_offers_only_creatable_formats_with_plain_descriptions(self):
        dialog = (APP_ROOT / self.DIALOG).read_text(encoding="utf-8")

        self.assertIn("if (capability.createSupported !== true)", dialog)
        self.assertIn('if (list[i].id === "zip")', dialog)
        for format_id in ("zip", "7z", "tar.xz", "tar.zst", "tar.gz", "tar"):
            with self.subTest(format_id=format_id):
                self.assertIn(f'if (id === "{format_id}")', dialog)

    def test_every_dialog_string_uses_a_literal_i18n_key(self):
        dialog = (APP_ROOT / self.DIALOG).read_text(encoding="utf-8")

        # Literal keys keep tools/validate_i18n.py able to see every string.
        self.assertNotIn("t(key", dialog.replace("function t(key, fallback)", ""))
        self.assertGreaterEqual(
            dialog.count('t("apps.explorer.components.common.compress_archive_dialog.'),
            15,
        )

    def test_create_result_selects_archive_in_current_folder(self):
        controller = (EXPLORER_ROOT / "src/controllers/archive_controller.cpp").read_text(encoding="utf-8")
        facade = (EXPLORER_ROOT / "src/controllers/app_state_facade.h").read_text(encoding="utf-8")
        ops = (APP_ROOT / "state/FileOperationsState.qml").read_text(encoding="utf-8")

        self.assertIn("bool ArchiveController::startArchiveCreation(", controller)
        self.assertIn('const bool publishesResult = completedOperation == QStringLiteral("extract")', controller)
        self.assertIn('|| completedOperation == QStringLiteral("create");', controller)
        self.assertIn("Q_INVOKABLE bool startArchiveCreation(", facade)
        self.assertIn("Q_INVOKABLE bool pathExists(const QString &path) const;", facade)
        self.assertIn("return bridge ? bridge.startArchiveCreation(sources, archiveName, format, profile) : false", ops)


class ExplorerArchiveAdmissionTests(unittest.TestCase):
    def test_archive_actions_are_disabled_while_native_archive_is_running(self):
        menu = (APP_ROOT / "components/common/FileContextMenu.qml").read_text(encoding="utf-8")
        facade = (EXPLORER_ROOT / "src/controllers/app_state_facade.cpp").read_text(encoding="utf-8")
        archive = (EXPLORER_ROOT / "src/controllers/archive_controller.cpp").read_text(
            encoding="utf-8"
        )

        self.assertIn("readonly property bool archiveOperationAvailable", menu)
        self.assertNotIn("createArchiveAvailable", menu)
        self.assertIn("if (!isArchiveTarget || !archiveOperationAvailable)", menu)
        # Compress always opens the dialog, which explains a busy or empty-format state instead of ignoring the click.
        self.assertIn("function openCompressionDialog()", menu)
        self.assertIn("if (!canCompressTarget)", menu)
        self.assertIn("actionEnabled: menuRoot.canCompressTarget", menu)
        self.assertIn("readonly property var createCapabilities", menu)
        self.assertIn("AppState.archiveCapabilities.filter", menu)
        self.assertNotIn("rarAvailable", menu)
        self.assertNotIn("compressionFormats", menu)
        self.assertNotIn("checkExecutable(\"rar\")", menu)
        self.assertIn("bool AppStateFacade::archiveWorkflowOccupied() const", facade)
        self.assertIn(
            "return m_running || m_passwordPrompt || m_conflict;",
            archive,
        )
        self.assertIn("if (archiveWorkflowOccupied() || m_archive == nullptr", facade)

    def test_archive_menu_uses_capabilities_profiles_and_real_extract_actions(self):
        menu = (APP_ROOT / "components/common/FileContextMenu.qml").read_text(encoding="utf-8")
        main = (APP_ROOT / "Main.qml").read_text(encoding="utf-8")
        controller = (EXPLORER_ROOT / "src/controllers/archive_controller.cpp").read_text(
            encoding="utf-8"
        )

        self.assertIn("Common.CompressArchiveDialog {", menu)
        self.assertNotIn("compressionArchiveName", menu)
        self.assertNotIn("compressionProfile", menu)
        self.assertNotIn("compressionDialogOpen", menu)
        self.assertIn("file_context_menu.label.extrair\"]", menu)
        self.assertIn("file_context_menu.label.extrair_para\"]", menu)
        self.assertNotIn('label: "Extract Here"', menu)
        self.assertNotIn("runExtractToNamedFolder", menu)
        self.assertIn("function runExtract()", menu)
        self.assertIn("AppState.startArchiveExtractionAuto(itemPath, AppState.currentPath)", menu)
        self.assertNotIn("AppState.startArchiveExtractionHere", menu)
        self.assertIn('signal extractToRequested(string archivePath)', menu)
        self.assertIn("extractToRequested(archivePath)", menu)
        self.assertNotIn("pendingExtractionPath", menu)
        self.assertNotIn("FileDialog {", menu)
        self.assertIn('mode: "select_folder"', main)
        self.assertIn('dialogTitle: "Extract archive to…"', main)
        self.assertIn("AppState.startArchiveExtractionTo", main)
        self.assertIn("function canonicalArchiveStem(name)", (APP_ROOT / "AppState.qml").read_text(encoding="utf-8"))
        self.assertNotIn('label: "Merge"', menu)
        self.assertIn('lower.endsWith(QStringLiteral(".tzst"))', controller)
        self.assertIn(
            'compressDialog.reportStart(AppState.startArchiveCreation(sources, archiveName, format, "balanced"))',
            menu,
        )

    def test_file_views_forward_extract_requests_without_removing_dialog_gating(self):
        for relative in [
            "components/views/FileListView.qml",
            "components/views/FileIconView.qml",
        ]:
            source = (APP_ROOT / relative).read_text(encoding="utf-8")
            with self.subTest(relative=relative):
                self.assertIn("signal extractToRequested(string archivePath)", source)
                self.assertIn("target: contextMenuLoader.item", source)
                self.assertIn("root.extractToRequested(archivePath)", source)
                self.assertIn("active: !AppState.dialogActive", source)

    def test_file_dialog_browser_loader_is_lifecycle_aware(self):
        file_dialog = (APP_ROOT / "FileDialog.qml").read_text(encoding="utf-8")
        self.assertIn("active: dialog.pickerOpen && AppState.dialogActive", file_dialog)

    def test_file_dialog_is_a_separate_transient_window_in_app_mode(self):
        file_dialog = (APP_ROOT / "FileDialog.qml").read_text(encoding="utf-8")
        portal_dialog = (APP_ROOT / "PortalDialog.qml").read_text(encoding="utf-8")
        main = (APP_ROOT / "Main.qml").read_text(encoding="utf-8")

        self.assertNotIn("Dialog {", file_dialog.replace("FileDialog {", ""))
        self.assertIn("import QtQuick.Window 2.15", file_dialog)
        self.assertIn("Window {\n        id: pickerWindow", file_dialog)
        self.assertIn("flags: Qt.Dialog", file_dialog)
        self.assertIn("modality: Qt.WindowModal", file_dialog)
        self.assertIn("transientParent: dialog.parentWindow", file_dialog)
        self.assertIn("readonly property var parentWindow: Window.window", file_dialog)
        self.assertIn("title: dialog.dialogTitle", file_dialog)
        self.assertIn("width: 900", file_dialog)
        self.assertIn("height: 600", file_dialog)
        self.assertIn("minimumWidth: 640", file_dialog)
        self.assertIn("minimumHeight: 420", file_dialog)
        self.assertIn("color: dialog.surfaceColor", file_dialog)
        self.assertIn("Qt.rgba(Theme.bg.r, Theme.bg.g, Theme.bg.b, 1)", file_dialog)
        self.assertNotIn("Overlay.modal", file_dialog)
        self.assertNotIn("dim: true", file_dialog)

    def test_file_dialog_session_emits_once_and_restores_main_folder(self):
        file_dialog = (APP_ROOT / "FileDialog.qml").read_text(encoding="utf-8")

        self.assertIn("property string returnPath", file_dialog)
        self.assertIn("returnPath = inlineHost ? \"\" : AppState.currentPath", file_dialog)
        self.assertIn("AppState.navigateTo(previous)", file_dialog)
        self.assertIn("if (!pickerOpen)\n            return", file_dialog)
        self.assertIn("close.accepted = false", file_dialog)
        self.assertIn("sequence: \"Escape\"", file_dialog)
        self.assertIn('sequences: ["Return", "Enter"]', file_dialog)

    def test_portal_mode_hosts_the_picker_body_inline(self):
        portal_dialog = (APP_ROOT / "PortalDialog.qml").read_text(encoding="utf-8")
        file_dialog = (APP_ROOT / "FileDialog.qml").read_text(encoding="utf-8")

        self.assertIn("active: dialog.inlineHost && dialog.pickerOpen", portal_dialog)
        self.assertIn("sourceComponent: dialog.bodyComponent", portal_dialog)
        self.assertIn("readonly property bool inlineHost: AppState.isPortalDialog", file_dialog)
        self.assertIn("active: dialog.pickerOpen && !dialog.inlineHost", file_dialog)

    def test_clean_install_requires_the_file_dialog_runtime_asset(self):
        verifier = (REPO_ROOT / "scripts/verify_explorer_clean_install.py").read_text(
            encoding="utf-8"
        )
        self.assertIn('runtime / "Apps/Explorer/FileDialog.qml"', verifier)

    def test_dormant_archive_continuation_dialogs_follow_native_state(self):
        main_qml = (APP_ROOT / "Main.qml").read_text(encoding="utf-8")
        app_state = (APP_ROOT / "AppState.qml").read_text(encoding="utf-8")
        file_ops_qml = (APP_ROOT / "state" / "FileOperationsState.qml").read_text(
            encoding="utf-8"
        )

        self.assertIn("visible: AppState.archivePasswordPromptVisible", main_qml)
        self.assertIn("visible: AppState.archiveConflictVisible", main_qml)
        self.assertIn(
            "readonly property QtObject nativeAppState: NativeAppState",
            app_state,
        )
        self.assertIn(
            "function onArchiveStateChanged()",
            file_ops_qml,
        )
        self.assertIn('ops.archivePassword = ""', file_ops_qml)
        self.assertIn("snapshot.state === \"success\"", file_ops_qml)
        self.assertIn("snapshot.state === \"cancelled\"", file_ops_qml)
        self.assertIn("snapshot.state === \"failed\"", file_ops_qml)
        self.assertIn("currentArchiveOperationSnapshot()", file_ops_qml)


class ExplorerDialogAndDragRegressionTests(unittest.TestCase):
    def test_views_do_not_assume_main_window_focus_helper_exists(self):
        for relative in [
            "components/views/FileIconView.qml",
            "components/views/FileListView.qml",
        ]:
            with self.subTest(relative=relative):
                source = (APP_ROOT / relative).read_text(encoding="utf-8")
                self.assertNotIn("root.Window.window.focusFileSurface()", source)
                self.assertIn("ViewShared.focusFileSurface(root)", source)

    def test_drag_drop_detects_internal_multi_selection_without_drop_source(self):
        drag_support = (FILES_MODULE_ROOT / "DragDropSupport.js").read_text(encoding="utf-8")
        icon_view = (APP_ROOT / "components" / "views" / "FileIconView.qml").read_text(encoding="utf-8")
        list_view = (APP_ROOT / "components" / "views" / "FileListView.qml").read_text(encoding="utf-8")

        self.assertIn("function dropModeFor(drop, appState)", drag_support)
        self.assertIn("selectedPathsInCurrentFolder", drag_support)
        self.assertIn("DragDropSupport.handleDroppedUrls(AppState, drop, destinationPath)", list_view)
        self.assertIn("DragDropSupport.handleDroppedUrls(AppState, drop, destinationPath)", icon_view)
        self.assertNotIn("DragDropSupport.dropPaths(drop)", list_view)
        self.assertNotIn("DragDropSupport.dropPaths(drop)", icon_view)
        self.assertNotIn("dropFiles(", list_view)
        self.assertNotIn("dropFiles(", icon_view)
        for source in [icon_view, list_view]:
            self.assertIn("AppState.isPathSelected(itemPath)", source)
            self.assertIn("AppState.selectedPathsInCurrentFolder()", source)
            self.assertIn("return [itemPath]", source)

    def test_drag_drop_uses_normalized_paths_for_multi_file_moves(self):
        drag_support = (FILES_MODULE_ROOT / "DragDropSupport.js").read_text(encoding="utf-8")
        app_state = (APP_ROOT / "AppState.qml").read_text(encoding="utf-8")
        file_ops_qml = (APP_ROOT / "state" / "FileOperationsState.qml").read_text(encoding="utf-8")

        self.assertIn('dataAsString(drop, "text/uri-list")', drag_support)
        self.assertIn('dataAsString(drop, "text/plain")', drag_support)
        self.assertIn("appState.dropFilePaths(", drag_support)
        self.assertIn("AstreaFiles.DragDropSupport.handleDroppedUrls(AppState, drop, destinationPath)", (APP_ROOT / "components" / "views" / "FileIconView.qml").read_text(encoding="utf-8"))
        self.assertIn("function dropFilePaths(paths, destinationPath, mode)", app_state)
        self.assertIn("function dropFilePaths(paths, destination, mode)", file_ops_qml)
        self.assertIn("pendingPasteRename", file_ops_qml)
        self.assertNotIn("Process {", file_ops_qml)

    def test_file_dialog_uses_astrea_components_and_multiple_selection(self):
        file_dialog = (APP_ROOT / "FileDialog.qml").read_text(encoding="utf-8")
        portal_dialog = (APP_ROOT / "PortalDialog.qml").read_text(encoding="utf-8")

        self.assertIn("import Astrea.Components 1.0 as UI", file_dialog)
        self.assertIn("property bool allowMultiple", file_dialog)
        self.assertIn("signal filesChosen(var files)", file_dialog)
        self.assertIn("UI.Button", file_dialog)
        self.assertIn("UI.SearchField", file_dialog)
        self.assertIn("UI.TextLabel", file_dialog)
        self.assertIn("dialog.allowMultiple = Boolean(options.multiple)", portal_dialog)
        self.assertIn("onFilesChosen", portal_dialog)
        self.assertNotIn("Bench File Dialog", portal_dialog)


    def test_remote_directories_disable_watchers_and_native_preview_scheduling(self):
        app_state = (APP_ROOT / "AppState.qml").read_text(encoding="utf-8")
        preview = (APP_ROOT / "state" / "PreviewState.qml").read_text(encoding="utf-8")

        self.assertIn("property bool remoteDirectoryActive: nativeAppState.remoteDirectoryActive", app_state)
        self.assertFalse((APP_ROOT / "state" / "NavigationState.qml").exists())
        self.assertNotIn("nativeNavigationActive", app_state)
        self.assertIn("requestVisibleThumbnailRange", preview)
        self.assertIn("requestSelectedThumbnail", preview)

class ExplorerDateFormattingRegressionTests(unittest.TestCase):
    def test_file_dates_fall_back_to_explicit_absolute_dates(self):
        preview_state = (APP_ROOT / "state" / "PreviewState.qml").read_text(encoding="utf-8")

        self.assertIn("function formatAbsoluteDate(date)", preview_state)
        self.assertIn("function padDatePart(value)", preview_state)
        self.assertIn('if (!(date instanceof Date) || isNaN(date.getTime())) return "—"', preview_state)
        self.assertIn('return formatAbsoluteDate(value)', preview_state)
        self.assertNotIn('return Qt.formatDate(date, "d MMM yyyy")', preview_state)

    def test_icon_view_date_groups_do_not_use_vague_old_bucket(self):
        view_shared = (APP_ROOT / "components" / "views" / "ViewShared.js").read_text(encoding="utf-8")

        self.assertIn("function monthYearLabel(date)", view_shared)
        self.assertIn('return "Ultimos 30 dias"', view_shared)
        self.assertIn("return monthYearLabel(date)", view_shared)
        self.assertNotIn('return "Mais antigos"', view_shared)


class ExplorerIconRenderingRegressionTests(unittest.TestCase):
    def test_icon_view_uses_a_propagating_background_mouse_area_for_context_menu(self):
        icon_view = (
            APP_ROOT / "components" / "views" / "FileIconView.qml"
        ).read_text(encoding="utf-8")

        self.assertNotRegex(
            icon_view,
            r"TapHandler\s*\{\s*acceptedButtons:\s*Qt\.RightButton",
        )
        self.assertIn(
            "acceptedButtons: Qt.RightButton\n"
            "            propagateComposedEvents: true",
            icon_view,
        )

    def test_context_menu_close_does_not_reference_removed_submenu_state(self):
        context_menu = (
            APP_ROOT / "components" / "common" / "FileContextMenu.qml"
        ).read_text(encoding="utf-8")
        close_menu = re.search(
            r"function closeMenu\(\)\s*\{(?P<body>.*?)\n\s*\}",
            context_menu,
            re.DOTALL,
        )

        self.assertIsNotNone(close_menu)
        self.assertIn("menuFrame.closeMenu()", close_menu.group("body"))
        self.assertNotIn("compressionSubmenuOpen", close_menu.group("body"))

    def test_context_menu_layer_sits_above_file_views(self):
        context_menu_layer = re.compile(
            r"Item \{\s+id: contextMenu\s+anchors\.fill: parent\s+z:\s*1000",
            re.DOTALL,
        )

        for relative_path in [
            "components/views/FileListView.qml",
            "components/views/FileIconView.qml",
        ]:
            source = (APP_ROOT / relative_path).read_text(encoding="utf-8")
            with self.subTest(relative_path=relative_path):
                self.assertRegex(source, context_menu_layer)

    def test_sidebar_symbolic_icons_use_alpha_mask_tinting(self):
        sidebar = (APP_ROOT / "components" / "layout" / "Sidebar.qml").read_text(
            encoding="utf-8"
        )

        self.assertEqual(sidebar.count("Common.SymbolicIcon"), 3)
        self.assertNotIn("layer.effect: MultiEffect", sidebar)

        symbolic_icon = (APP_ROOT / "components" / "common" / "SymbolicIcon.qml").read_text(
            encoding="utf-8"
        )
        self.assertIn("import Qt5Compat.GraphicalEffects", symbolic_icon)
        self.assertIn("OpacityMask", symbolic_icon)
        self.assertIn("maskSource: iconImage", symbolic_icon)
        self.assertIn("color: root.tintColor", symbolic_icon)

    def test_icon_grid_exposes_two_larger_zoom_presets(self):
        app_state = (APP_ROOT / "AppState.qml").read_text(encoding="utf-8")
        preview_state = (APP_ROOT / "state" / "PreviewState.qml").read_text(encoding="utf-8")
        icon_view = (APP_ROOT / "components" / "views" / "FileIconView.qml").read_text(encoding="utf-8")

        self.assertIn("readonly property real maxZoom: 2.0", app_state)
        self.assertIn("readonly property var thumbnailColumnStops: [18, 14, 10, 7, 5, 4, 3]", app_state)
        self.assertIn("readonly property var thumbnailScaleStops: [1.0, 1.08, 1.16, 1.26, 1.38, 1.65, 2.0]", app_state)
        self.assertIn("if (zoomLevel < 1.7) return 4", preview_state)
        self.assertIn("if (zoomLevel < 1.9) return 5", preview_state)
        self.assertIn("return 6", preview_state)
        self.assertIn("absoluteTileWidths: [72, 90, 120, 160, 220, 300, 400]", icon_view)
        self.assertIn("iconDecodeSizes: [48, 64, 96, 128, 160, 256, 384]", icon_view)
        self.assertIn("previewReqSizes: [128, 128, 160, 192, 256, 320, 384]", icon_view)
        self.assertIn("previewReqSizes[AppState.thumbnailLevel()]", icon_view)

    def test_large_icon_grid_fills_tiles_like_finder(self):
        icon_view = (APP_ROOT / "components" / "views" / "FileIconView.qml").read_text(encoding="utf-8")

        self.assertIn("thumbnailFillRatios: [0.55, 0.55, 0.55, 0.55, 0.55, 0.74, 0.78]", icon_view)
        self.assertIn("previewFillRatios: [0.82, 0.82, 0.82, 0.82, 0.86, 0.96, 0.98]", icon_view)
        self.assertIn("tileWidth * thumbnailFillRatios[AppState.thumbnailLevel()]", icon_view)
        self.assertIn("grid.iconSize * grid.previewFillRatios[AppState.thumbnailLevel()]", icon_view)
        self.assertIn("readonly property int   iconTopPad: AppState.thumbnailLevel() >= 5 ? 6 : 8", icon_view)
        self.assertIn("readonly property int   labelTopGap: AppState.thumbnailLevel() >= 5 ? 14 : 6", icon_view)
        self.assertIn("readonly property int   labelBottomPad: AppState.thumbnailLevel() >= 5 ? 12 : 0", icon_view)

    def test_icon_grid_decodes_theme_icons_at_stable_size_during_resize(self):
        icon_view = (APP_ROOT / "components" / "views" / "FileIconView.qml").read_text(encoding="utf-8")

        self.assertIn("readonly property int   iconDecodeSize", icon_view)
        self.assertIn(
            "AppState.richFileIconSource(tile.itemPath, tile.itemIsDir, tile.itemExecutable, grid.iconDecodeSize, tile.cachedIconName, tile.itemIconNames, tile.itemIconFileUrl, tile.itemIconFileVersion, root.effectiveDpr)",
            icon_view,
        )
        self.assertIn("readonly property int   iconDecodePhysicalSize", icon_view)
        self.assertIn("sourceSize: Qt.size(grid.iconDecodePhysicalSize, grid.iconDecodePhysicalSize)", icon_view)
        self.assertNotIn("sourceSize: Qt.size(grid.iconSize, grid.iconSize)", icon_view)

    def test_preview_surfaces_report_native_ranges_and_physical_decode_sizes(self):
        preview_state = (APP_ROOT / "state/PreviewState.qml").read_text(encoding="utf-8")
        app_state = (APP_ROOT / "AppState.qml").read_text(encoding="utf-8")
        icon_view = (APP_ROOT / "components/views/FileIconView.qml").read_text(encoding="utf-8")
        list_view = (APP_ROOT / "components/views/FileListView.qml").read_text(encoding="utf-8")
        panel = (APP_ROOT / "components/layout/PreviewPanel.qml").read_text(encoding="utf-8")
        sidebar = (APP_ROOT / "components/layout/Sidebar.qml").read_text(encoding="utf-8")

        for source in [icon_view, list_view, panel, sidebar]:
            self.assertIn("import QtQuick.Window 2.15", source)
            self.assertIn("devicePixelRatio", source)
            self.assertIn("Math.ceil", source)
        self.assertIn("AppState.requestVisibleThumbnailRange", icon_view)
        self.assertIn("grid.previewReqPhysicalSize", icon_view)
        self.assertIn("AppState.requestVisibleThumbnailRange", list_view)
        self.assertIn("root.previewPhysicalSize", list_view)
        self.assertIn("AppState.requestSelectedThumbnail(selectedPath, root.physicalDecodeSize(320))", panel)
        self.assertIn("onEffectiveDprChanged: selectedPreviewTimer.restart()", panel)
        self.assertIn("onSelectedPathChanged: selectedPreviewTimer.restart()", panel)
        self.assertNotIn("selectedPreviewUrl !== \"\"", panel)
        self.assertIn("sourceSize: Qt.size(root.physicalDecodeSize(320), root.physicalDecodeSize(240))", panel)
        self.assertIn("source: root.selectedPreviewSource", panel)
        self.assertIn("sourceSize: Qt.size(root.physicalDecodeSize(64), root.physicalDecodeSize(64))", panel)
        self.assertIn("root.effectiveDpr", sidebar)
        self.assertIn("onEffectiveDprChanged: root.schedulePreviewWork()", icon_view)
        self.assertIn("onEffectiveDprChanged: previewScheduleTimer.restart()", list_view)
        self.assertIn("function requestVisibleThumbnailRange", preview_state)
        self.assertIn("function requestSelectedThumbnail", preview_state)
        self.assertNotIn("requestThumbnailWarm", app_state + preview_state + icon_view + list_view + panel)
        self.assertNotIn("isPreviewableFile", app_state + preview_state + icon_view + list_view + panel)

    def test_native_icon_service_replaces_qml_theme_and_extension_selection(self):
        preview_state = (APP_ROOT / "state" / "PreviewState.qml").read_text(encoding="utf-8")
        app_state = (APP_ROOT / "AppState.qml").read_text(encoding="utf-8")
        icon_service = (EXPLORER_ROOT / "src" / "services" / "icon_theme_service.cpp").read_text(encoding="utf-8")

        self.assertIn("bridge.fileIconSource", preview_state)
        self.assertIn("bridge.richFileIconSource", preview_state)
        self.assertIn("iconThemeRevision", app_state)
        self.assertIn("nativeAppState.iconThemeRevision", app_state)
        self.assertIn("QMimeDatabase::MatchExtension", icon_service)
        self.assertIn("image://astrea-icons/theme/", icon_service)
        self.assertIn('QStringLiteral("desktop_icon_theme")', icon_service)
        self.assertNotIn('QStringLiteral("icon_theme")', icon_service)
        self.assertIn("configuredBaseTheme", icon_service)
        self.assertIn("resolveAppearanceVariant", icon_service)
        self.assertIn("AppearanceMode", icon_service)
        self.assertIn("symbolicIconSourceForNames", icon_service)

        self.assertIn("symbolicCandidatesForNames", icon_service)
        self.assertNotIn("mode=symbolic", icon_service)
        self.assertNotIn("symbolicImage", icon_service)
        provider = (EXPLORER_ROOT / "src/runtime/astrea_icon_image_provider.cpp").read_text(encoding="utf-8")
        self.assertNotIn("IconRenderMode::Symbolic", provider)
        for forbidden in [
            "MacTahoe-dark",
            ".local/share/icons/%1",
            "mimes/scalable",
            'var icons = { "pdf"',
        ]:
            with self.subTest(forbidden=forbidden):
                self.assertNotIn(forbidden, preview_state)

    def test_visible_file_views_schedule_metadata_independently_from_thumbnails(self):
        preview_state = (APP_ROOT / "state" / "PreviewState.qml").read_text(encoding="utf-8")
        app_state = (APP_ROOT / "AppState.qml").read_text(encoding="utf-8")
        for relative in [
            "components/views/FileIconView.qml",
            "components/views/FileListView.qml",
        ]:
            source = (APP_ROOT / relative).read_text(encoding="utf-8")
            with self.subTest(relative=relative):
                self.assertIn("scheduleVisibleFileVisualMetadata", source)
                self.assertIn("richFileIconSource", source)
                self.assertIn("fileEmblemNames", source)
        self.assertIn("function scheduleVisibleFileVisualMetadata", preview_state)
        self.assertIn("function scheduleVisibleFileVisualMetadata", app_state)
        self.assertIn("requestFileVisualMetadata", preview_state)

    def test_sidebar_uses_symbolic_pipeline_and_semantic_roles(self):
        sidebar = (APP_ROOT / "components/layout/Sidebar.qml").read_text(encoding="utf-8")
        preview_state = (APP_ROOT / "state/PreviewState.qml").read_text(encoding="utf-8")
        facade = (EXPLORER_ROOT / "src/controllers/app_state_facade.cpp").read_text(encoding="utf-8")

        self.assertIn('icon: "user-home"', sidebar)
        self.assertIn('icon: "computer"', sidebar)
        self.assertIn("bridge.sidebarIconSource", preview_state)
        self.assertIn("iconSourceForNames({iconName}", facade)
        self.assertIn("symbolicIconSourceForNames({iconName}", facade)

    def test_theme_images_are_synchronous_but_thumbnails_remain_async(self):
        for relative in [
            "components/views/FileIconView.qml",
            "components/views/FileListView.qml",
            "components/layout/PreviewPanel.qml",
            "components/layout/Sidebar.qml",
        ]:
            with self.subTest(relative=relative):
                source = (APP_ROOT / relative).read_text(encoding="utf-8")
                if relative == "components/layout/Sidebar.qml":
                    source += (APP_ROOT / "components/common/SymbolicIcon.qml").read_text(
                        encoding="utf-8"
                    )
                self.assertIn("asynchronous: false", source)
        icon_view = (APP_ROOT / "components/views/FileIconView.qml").read_text(encoding="utf-8")
        self.assertIn("const preview = tile.activePreviewUrl.toString()", icon_view)
        self.assertIn(
            "asynchronous = preview === \"\"\n                                        || (!AppState.isThumbnailCached(tile.activePreviewUrl, physicalSize)\n                                            && !(AppState.covering && cachedTier))",
            icon_view,
        )
        # Only cached XDG tiles decode on the GUI thread, and only while a cover waits; direct originals stay async.
        self.assertIn("const cachedTier = preview.indexOf(\"cacheTier=\") >= 0", icon_view)

    def test_theme_icon_fallbacks_retain_cached_image_while_loading(self):
        for relative in [
            "components/views/FileIconView.qml",
            "components/views/FileListView.qml",
            "components/layout/PreviewPanel.qml",
        ]:
            with self.subTest(relative=relative):
                source = (APP_ROOT / relative).read_text(encoding="utf-8")
                self.assertIn("cache: true", source)
                self.assertIn("retainWhileLoading: true", source)

    def test_file_views_separate_click_selection_from_drag_preparation(self):
        icon_view = (APP_ROOT / "components/views/FileIconView.qml").read_text(encoding="utf-8")
        list_view = (APP_ROOT / "components/views/FileListView.qml").read_text(encoding="utf-8")
        shared = (APP_ROOT / "components/views/ViewShared.js").read_text(encoding="utf-8")

        self.assertIn("appState.handleSelection(fileName, index, ctrl, shift, false)", shared)
        self.assertIn("appState.prepareSelectionForDrag(fileName, index)", shared)
        self.assertIn("ViewShared.prepareSelectionForDrag", icon_view)
        self.assertIn("ViewShared.prepareSelectionForDrag", list_view)
        self.assertIn("property bool dragStartScheduled: false", list_view)
        self.assertIn("!(hover.pressedButtons & Qt.LeftButton)", list_view)


class ExplorerSidebarClosureTests(unittest.TestCase):
    def test_favorites_use_native_model_transactions_and_proxy_dragging(self):
        sidebar = (APP_ROOT / "components/layout/Sidebar.qml").read_text(encoding="utf-8")
        app_state = (APP_ROOT / "AppState.qml").read_text(encoding="utf-8")

        self.assertIn("ListView", sidebar)
        self.assertIn("model: nativeFavoritesModel ? AppState.sidebarFavoritesModel : AppState.sidebarFavorites", sidebar)
        self.assertIn("target: null", sidebar)
        self.assertIn("AppState.beginSidebarFavoriteDrag", sidebar)
        self.assertIn("AppState.previewSidebarFavoriteMove", sidebar)
        self.assertIn("AppState.commitSidebarFavoriteDrag", sidebar)
        self.assertIn("AppState.cancelSidebarFavoriteDrag", sidebar)
        self.assertIn("favoriteInsertionMarker", sidebar)
        self.assertIn("favoriteProxy", sidebar)
        self.assertIn("enabled: sbItem.acceptsDrop && !favoritesList.favoriteDragActive", sidebar)
        self.assertNotIn("application/x-astrea-sidebar-favorite", sidebar)
        self.assertNotIn("if (drop.accepted)", sidebar)
        self.assertIn("sidebarFavoritesModel", app_state)
        self.assertIn("nativeAppState.beginSidebarFavoriteDrag", app_state)

    def test_favorite_drag_proxy_reuses_sidebar_item_visuals(self):
        sidebar = (APP_ROOT / "components/layout/Sidebar.qml").read_text(encoding="utf-8")

        self.assertIn("SidebarItem {\n                id: favoriteProxy", sidebar)
        self.assertIn("icon: favoritesList.favoriteDragIcon", sidebar)
        self.assertIn("label: favoritesList.favoriteDragLabel", sidebar)
        self.assertIn("path: favoritesList.favoriteDragPath", sidebar)
        self.assertIn("isFavoriteRow: false", sidebar)
        self.assertIn("enabled: false", sidebar)
        self.assertNotIn("Rectangle {\n                id: favoriteProxy", sidebar)

    def test_devices_bind_variant_maps_and_render_backend_subtitle(self):
        sidebar = (APP_ROOT / "components/layout/Sidebar.qml").read_text(encoding="utf-8")

        self.assertIn("deviceId:    modelData.id", sidebar)
        self.assertIn("icon:        modelData.icon || \"drive-harddisk\"", sidebar)
        self.assertIn("label:       modelData.title || modelData.devicePath || \"Device\"", sidebar)
        self.assertIn("subtitle:    modelData.subtitle || \"\"", sidebar)
        self.assertIn("visible: deviceItem.subtitle !== \"\"", sidebar)
        self.assertIn("text: deviceItem.subtitle", sidebar)

if __name__ == "__main__":
    unittest.main()
