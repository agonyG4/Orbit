# Explorer File Dialog Ownership Design

## Goal

Remove the recursive QML ownership cycle between Explorer file views, their transient context menus, and the folder picker used by archive extraction.

## Root cause

Both `FileListView.qml` and `FileIconView.qml` create `FileContextMenu.qml` through a Loader that is inactive while `AppState.dialogActive` is true. `FileContextMenu.qml` directly owns an extraction `FileDialog.qml`; that dialog creates another Explorer file view. Opening the picker sets `dialogActive` immediately, so the Loader destroys the menu and its owned picker while it is opening. Lazy-loading the picker alone cannot solve the ownership invalidation.

## Chosen architecture

`Main.qml`, the stable Explorer composition root, owns one extraction `FileDialog` configured with `mode: "select_folder"`. `FileContextMenu` keeps archive admission guards and emits `extractToRequested(archivePath)` after closing itself. Both file-view types expose the same signal by forwarding the Loader item's signal with `Connections`. `Main.qml` stores the pending archive source, chooses `AppState.currentPath || AppState.homePath` as the picker start folder, opens the stable picker, and starts `AppState.startArchiveExtractionTo()` only after a valid destination is selected. Rejection and cancellation clear pending state.

The existing `active: !AppState.dialogActive` gating remains on normal file-view context-menu Loaders. The `FileDialog.qml` internal browser Loader becomes lifecycle-aware and is active only while the dialog is visible and dialog mode is active, so a closed picker owns no Explorer view.

## Runtime contract

The authoritative runtime required-file set and the clean-install verifier both include `Apps/Explorer/FileDialog.qml`. The resolver test fixture must create that file so incomplete installed runtimes are rejected before QML startup.

## Verification contract

Runtime C++ regressions instantiate the real staged Explorer QML with the existing native `AppStateFacade` fixture. They verify that a normal file view obtains a non-null context-menu Loader item and that a closed `FileDialog` does not instantiate its internal browser view. The focused self-test observes an event-loop turn so deferred Loader warnings are surfaced. Existing archive source assertions move picker ownership expectations from `FileContextMenu.qml` to `Main.qml` without changing archive backend semantics.

## Scope

No changes to native `AppStateFacade` state, archive controllers/providers, destination semantics, portal dialog behavior, or unrelated Explorer components.
