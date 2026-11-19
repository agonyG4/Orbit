# Explorer File Dialog Ownership Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Remove the recursive and self-invalidating Explorer extraction-picker ownership cycle while preserving archive actions, modal gating, portal behavior, and runtime-manifest validation.

**Architecture:** `Main.qml` owns one extraction `FileDialog` and local pending source state. `FileContextMenu.qml` emits `extractToRequested`; `FileListView.qml` and `FileIconView.qml` forward that signal from their Loader item; `Main.qml` opens the stable picker and starts extraction after a valid destination. The picker’s internal browser Loader is active only while the dialog is visible and `AppState.dialogActive` is true.

**Tech Stack:** Qt 6/QML, Qt Quick Controls, QtTest/QQmlEngine, Python unittest source guards, CMake, existing `build/debug` tree.

## Global Constraints

- Keep `active: !AppState.dialogActive` on both normal file-view context-menu Loaders.
- Keep the pending archive source in `Main.qml`, not native `AppStateFacade`.
- Keep one stable extraction picker owned by `Main.qml`.
- Do not change archive backend/controller semantics or add timing workarounds.
- Use the existing checkout and `build/debug`; do not create an alternate build tree.
- Use `rtk` for commands and commit changes in this Git repository.

---

### Task 1: Add runtime QML regressions and manifest RED guards

**Files:**
- Modify: `apps/explorer/tests/cpp/tst_app_state_compatibility.cpp`
- Modify: `apps/explorer/tests/cpp/tst_runtime_paths.cpp`
- Modify: `apps/explorer/tests/qml/test_explorer_qml.py`

**Interfaces:**
- Test helper creates a real `AppStateFacade`, registers `NativeAppState`, and instantiates staged `FileListView.qml`, `FileIconView.qml`, and `FileDialog.qml` through `QQmlEngine`/`QQmlComponent`.
- Runtime fixture’s required-file list contains `Apps/Explorer/FileDialog.qml`.

- [ ] **Step 1: Add a runtime test for both normal file views.** Create a helper that loads each real staged view, creates it, waits one event-loop turn, locates its `QQuickLoader`, and asserts its `item` is non-null. Assert each view exposes the `extractToRequested(QString)` signal. The current nested dialog cycle must fail creation or leave the context-menu item unavailable.
- [ ] **Step 2: Add a runtime test for a closed folder picker.** Instantiate the real staged `FileDialog.qml` without opening it, locate its internal browser Loader, and assert the dialog is hidden and the Loader item is null after an event-loop turn. The current eager Loader must fail this assertion because it creates a view while closed.
- [ ] **Step 3: Add the required-file fixture entry.** Add `Apps/Explorer/FileDialog.qml` to `createRuntimeRoot()` so the fixture mirrors the production resolver contract.
- [ ] **Step 4: Update source guards for ownership.** Assert archive picker mode and `startArchiveExtractionTo` are in `Main.qml`, the context menu emits the request signal and no longer contains a `FileDialog`, both views forward the signal while retaining dialog gating, and the picker Loader has lifecycle gating.
- [ ] **Step 5: Build only the affected test targets and run them.**

Run: `rtk run -- cmake --build --preset debug --target tst_app_state_compatibility tst_runtime_paths`

Expected: RED; the new runtime tests fail against the current recursive/eager implementation, with no production QML changes yet.

- [ ] **Step 6: Commit the test-first regression.**

```bash
rtk git add apps/explorer/tests/cpp/tst_app_state_compatibility.cpp apps/explorer/tests/cpp/tst_runtime_paths.cpp apps/explorer/tests/qml/test_explorer_qml.py
rtk git commit -m "test: cover Explorer dialog ownership lifecycle"
```

### Task 2: Move extraction-picker ownership to the composition root

**Files:**
- Modify: `apps/explorer/qml/components/common/FileContextMenu.qml`
- Modify: `apps/explorer/qml/components/views/FileListView.qml`
- Modify: `apps/explorer/qml/components/views/FileIconView.qml`
- Modify: `apps/explorer/qml/Main.qml`

**Interfaces:**
- `FileContextMenu` produces `signal extractToRequested(string archivePath)`.
- Both view roots produce the same signal and forward `contextMenuLoader.item.extractToRequested` declaratively.
- `Main.qml` consumes the active view’s signal, stores `pendingExtractionPath`, and owns `extractionFolderDialog`.

- [ ] **Step 1: Remove nested picker state and add the request signal.** Delete `pendingExtractionPath` and the nested `FileDialog` from `FileContextMenu.qml`. Keep archive-target and workflow-availability guards in `runExtractTo()`, capture `itemPath` in a local string, close the menu, and emit `extractToRequested(archivePath)`.
- [ ] **Step 2: Add identical forwarding contracts to both views.** Declare `signal extractToRequested(string archivePath)` on each view root. Add `Connections` targeting `contextMenuLoader.item` and forward `onExtractToRequested`; leave each Loader’s `active: !AppState.dialogActive` unchanged.
- [ ] **Step 3: Give the main view Loader an ID and wire the request.** Add `id: mainViewLoader`; connect `mainViewLoader.item.extractToRequested` with `Connections`. Reject empty paths, set `pendingExtractionPath`, set `extractionFolderDialog.startFolder` to `AppState.currentPath || AppState.homePath`, and call `openDialog()`.
- [ ] **Step 4: Add one stable picker under `ApplicationWindow`.** Configure `mode: "select_folder"` and title `Extract archive to…`. On valid `fileChosen`, snapshot and clear the pending source before calling `AppState.startArchiveExtractionTo(sourcePath, destinationPath)`. Clear pending state on `rejected` and `closed` so cancellation cannot reuse stale state.
- [ ] **Step 5: Run the new runtime tests.**

Run: `rtk ctest --test-dir build/debug -R '^(app_state_compatibility|runtime_paths)$' --output-on-failure`

Expected: the view instantiation and ownership regressions turn GREEN.

- [ ] **Step 6: Commit the minimal QML ownership change.**

```bash
rtk git add apps/explorer/qml/components/common/FileContextMenu.qml apps/explorer/qml/components/views/FileListView.qml apps/explorer/qml/components/views/FileIconView.qml apps/explorer/qml/Main.qml
rtk git commit -m "fix: stabilize Explorer extraction picker ownership"
```

### Task 3: Make FileDialog browser lifecycle-aware and harden runtime manifests

**Files:**
- Modify: `apps/explorer/qml/FileDialog.qml`
- Modify: `apps/explorer/src/runtime/explorer_runtime_paths.cpp`
- Modify: `apps/explorer/tests/cpp/tst_runtime_paths.cpp`
- Modify: `scripts/verify_explorer_clean_install.py`

**Interfaces:**
- The FileDialog browser Loader remains the existing list/icon `sourceComponent` choice and is active only while `dialog.visible && AppState.dialogActive`.
- Runtime resolution rejects a root missing `Apps/Explorer/FileDialog.qml`; the clean-install verifier checks the same file.

- [ ] **Step 1: Gate the FileDialog browser Loader.** Add `active: dialog.visible && AppState.dialogActive` without changing the list/icon component selection.
- [ ] **Step 2: Add the production required-file entry.** Insert `Apps/Explorer/FileDialog.qml` beside the other Explorer QML required files.
- [ ] **Step 3: Add clean-install verification.** Add the installed `Apps/Explorer/FileDialog.qml` path to the verifier’s authoritative required-file return list.
- [ ] **Step 4: Add the missing-file resolver regression.** Extend the runtime-path test to remove `Apps/Explorer/FileDialog.qml` from an otherwise valid fixture and assert the resolver marks the root invalid with a diagnostic naming the missing path.
- [ ] **Step 5: Run resolver and lifecycle tests.**

Run: `rtk run -- cmake --build --preset debug --target tst_app_state_compatibility tst_runtime_paths` and `rtk ctest --test-dir build/debug -R '^(app_state_compatibility|runtime_paths)$' --output-on-failure`

Expected: PASS, with the closed-dialog Loader item absent and the missing runtime file rejected.

### Task 4: Full verification and final review

**Files:**
- Review: all changed files and Git diff.

- [ ] **Step 1: Run the focused Python suite.**

`rtk run -- python3 -m unittest discover -s apps/explorer/tests/qml -p 'test*.py'`

- [ ] **Step 2: Build focused C++ targets and run focused CTest.**

```bash
rtk run -- cmake --build --preset debug --target tst_app_state_compatibility tst_real_main_qml tst_runtime_paths
rtk ctest --test-dir build/debug -R '^(app_state_compatibility|real_main_qml|runtime_paths)$' --output-on-failure
```

- [ ] **Step 3: Run the complete requested verification.**

```bash
rtk run -- cmake --build --preset debug
rtk ctest --preset debug --output-on-failure
rtk cargo test --workspace --locked
rtk run -- python3 scripts/verify_explorer_clean_install.py
rtk run -- python3 scripts/verify_orbit_source_gate.py
rtk git diff --check
```

- [ ] **Step 4: Inspect the final diff.** Confirm there is one picker owned by `Main.qml`, no stale `pendingExtractionPath` in the menu, no archive/backend edits, no timer workaround, preserved context-menu gating, complete pending-state cleanup, and synchronized runtime required-file lists.
- [ ] **Step 5: Commit the implementation and verification-ready final state.**

```bash
rtk git add apps/explorer/qml apps/explorer/src/runtime/explorer_runtime_paths.cpp apps/explorer/tests/cpp/tst_app_state_compatibility.cpp apps/explorer/tests/cpp/tst_runtime_paths.cpp apps/explorer/tests/qml/test_explorer_qml.py scripts/verify_explorer_clean_install.py
rtk git commit -m "fix: prevent Explorer file dialog lifecycle recursion"
```
