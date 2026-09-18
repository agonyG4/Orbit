# Explorer Extraction Runtime Coverage Plan

> **For agentic workers:** Execute this plan inline with the existing Explorer runtime test infrastructure; do not dispatch subagents.

**Goal:** Add an end-to-end Qt/QML regression that exercises the real extraction signal and dialog lifecycle without changing the intentional production architecture.

**Architecture:** Extend `tst_app_state_compatibility.cpp` with a real staged `Main.qml` object, locate its active view, context-menu Loader, stable extraction `FileDialog`, and internal browser Loader through QObject relationships, then drive the existing QML signal and dialog signals. Assert the native `AppStateFacade` archive request boundary through the existing fake backend.

**Tech Stack:** Qt 6 QML, `QQmlEngine`/`QQmlComponent`, QtTest, existing `AppStateFacade` and `FakeRustBackendClient`, existing `build/debug` tree.

## Global Constraints

- Do not modify production QML unless the runtime test demonstrates a real defect.
- Do not add sleeps, timers, retry loops, test hooks, duplicated dialogs, or a new testing framework.
- Use one event-loop turn with existing QtTest event processing where popup/Loader state propagation requires it.
- Preserve the current `Main.qml` ownership and `!AppState.dialogActive` context-menu gating.
- Use `rtk`, the existing checkout/build tree, and commit the test-only change.

---

### Task 1: Add the end-to-end runtime regression

**Files:**
- Modify: `apps/explorer/tests/cpp/tst_app_state_compatibility.cpp`

**Interfaces:**
- Use the existing `ArchiveFacadeFixture` and register its real `AppStateFacade` as `NativeAppState`.
- Load staged `Apps/Explorer/Main.qml` using the existing runtime import path.
- Find the active view Loader, its loaded `FileContextMenu`, the stable extraction `FileDialog`, and the dialog’s browser Loader from real QObject instances.

- [x] **Step 1: Add the test declaration and QObject lookup helpers.**
- [x] **Step 2: Instantiate real `Main.qml` and assert the active view/menu signal boundary.** Invoke `extractToRequested("/tmp/example.zip")` on the loaded menu and assert the view signal receives the same source.
- [x] **Step 3: Assert opening transitions.** Verify `dialogActive`, normal context-menu Loader unload, stable picker lifetime, and internal browser Loader activation.
- [x] **Step 4: Assert cancellation transitions.** Reject the real picker, process the resulting event turn, and verify pending source cleanup plus restored context-menu Loader.
- [x] **Step 5: Assert destination completion.** Reopen through the same active-view signal, navigate the real dialog to `/tmp/example-destination`, invoke its `chooseCurrentSelection()` method, and assert the fake backend receives `into-directory` with the original archive source and destination.

### Task 2: RED/GREEN and verification

- [x] **Step 1: Build/run the focused test before any implementation adjustment.**

  Run: `rtk cmake --build --preset debug --target tst_app_state_compatibility`

  Run: `rtk run -- build/debug/tst_app_state_compatibility mainExtractionDialogLifecycleAndSignalPath`

  Expected: RED only if the current runtime behavior violates one of the requested lifecycle assertions. If it is GREEN, retain production unchanged and report that the coverage test validates the existing fix; do not manufacture a production edit.

- [x] **Step 2: If RED, inspect the failure and make only an evidence-backed production correction.** The historical baseline was RED; current production remained unchanged.
- [x] **Step 3: Run the focused C++ test and existing Explorer verification suite.**
- [x] **Step 4: Inspect the diff, run `rtk git diff --check`, and commit the test-only or evidence-backed change.**
