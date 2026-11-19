# Adaptive Thumbnails Implementation Plan

> **For agentic workers:** Use subagent-driven-development for the Luna policy task; parent implements integration and performs review as requested.

**Goal:** Make thumbnail preparation follow default folders and decaying folder usage, with persisted controls.
**Architecture:** A deterministic Qt Core policy service owns JSON history and folder modes. A background coordinator scans bounded local trees outside the GUI thread and sends small batches through the existing backend only when foreground work is idle. Settings and QML expose the existing thumbnail switch and folder modes.
**Tech Stack:** C++/Qt 6, QML, existing Rust backend/cache.

## Global Constraints

- Source remains in home checkout; normal builds/tests and compilation temps on stable Aether paths.
- Main only; commit logical work; preserve pre-existing .gitignore and application app_id changes.
- No duplicate thumbnail generation/cache implementation, no background network/removable traversal.
- Parent performs requested review and integration; Luna owns only the isolated policy files.

### Task 1: Deterministic policy and persistence (Luna)

Files: services/thumbnail_preparation_policy.{h,cpp}, tests/cpp/tst_thumbnail_preparation_policy.cpp, under apps/explorer. Read .superpowers/adaptive-thumbnails/policy-brief.md for exact signatures/thresholds. Add behavioral tests first for distinct-day promotion, decay/hysteresis, explicit/default modes, bounds, invalid paths, persistence and malformed state. Compile/run using a temporary CMake target in the existing Aether build or coordinate parent CMake edits. Parent owns production CMake.
- [x] Red test evidence.
- [x] Implementation and green tests.
- [x] Parent spec/quality review and logical commit.

### Task 2: Idle background coordinator (parent)

Files: controllers/thumbnail_preparation_controller.{h,cpp}; preview_controller.{h,cpp}; native runtime wiring and CMake. Add tests with a real temporary directory and fake backend capturing utility calls. Prove disabled/no foreground idle produces no work; active foreground blocks dispatch; background batches stay bounded; excluded trees are not traversed; source changes become eligible again; disabling ignores stale scan results. Expose PreviewController::hasPendingWork() and use it as a dispatch guard. Off-thread scans must have bounded traversal and lifetime-safe result delivery. User-visible visits commit only after successful navigation dwell.
- [x] Tests fail for missing coordinator.
- [x] Implement controller and integrate with existing backend/navigation.
- [x] Green controller and existing preview/navigation regressions.

### Task 3: Persisted controls, integration and review (parent)

Files: SettingsService, ExplorerSettingsController, AppStateFacade, AppState.qml, PreviewState.qml, Toolbar.qml, corresponding tests and PREVIEW_PIPELINE.md. Save previewsEnabled (default true), restore into navigation, expose automatic/always/on-open folder modes and main thumbnail toggle. Test persistence across restart and ensure view switch changes rendering without modifying cached source state. Run relevant suites on Aether, review all changes, commit, then refresh home Release intended for use following user commands if SDK rebuild is required.
- [x] Red persisted-toggle regression.
- [x] Implement UI/settings wiring and update architecture docs.
- [x] Build/tests, parent whole-change review, commits and local Explorer Release.

## Completed review and verification

Luna implemented the isolated policy and PDF generator; the parent reviewed both and integrated the background coordinator, persistence and QML controls. Parent review removed implicit policy writes from worker snapshots, added history-cap eviction fallback, bounded state output and fixed far-future stored dates blocking new visits. The coordinator rotates candidate windows and schedules roots by oldest due time. Runtime tests caught and fixed blank icon slots when disabling loaded thumbnails and a missing live metadata dependency in list view. Selected-panel preview remains independent of the grid toggle.

PDF support uses optional system pdftoppm to render only the first page through the same standard cache. Warm cached PDFs/videos are discoverable during initial listing without generating or fully decoding PNGs there. Existing listing expectations were updated to verify that behavior while retaining the zero full-validation invariant.

Verification on Aether: seven relevant CTest suites passed; backend 184 unit tests and three integration tests passed; Python 56 tests passed; real grid/list toggle runtime cases passed; Explorer self-test loaded the production QML successfully. The modified thumbnail Rust file passes rustfmt edition 2024. No branch created; original user .gitignore and Wayland app_id changes are excluded from commits.
