# Explorer Window Controls Implementation Plan

> Execute inline using executing-plans; the user prohibits subagents and has approved execution.

**Goal:** Integrate window controls into Explorer's top-right toolbar.

**Architecture:** Small QML WindowControls and WindowResizeHandles components use the owning Qt window. Toolbar supplies theme colors and background move/double-click handling; Main opts into a frameless window and places the toolbar before tabs.

**Tech Stack:** Qt 6.11+, QML, C++ QtTest, CMake.

## Global Constraints

- Work on main and preserve unrelated modifications.
- Build/test output and caches: /mnt/Aether/Desktop/GitHub/Orbit-build only.
- No subagents. Commit completed logical changes.

## Task 1: Window chrome

Files: create `apps/explorer/qml/components/layout/WindowControls.qml` and `WindowResizeHandles.qml`; modify `Main.qml`, `components/layout/Toolbar.qml`, and `tests/cpp/CMakeLists.txt`; create `tests/cpp/tst_window_chrome.cpp`.

- [x] Add a Qt Quick test loading the actual components in a QQuickWindow. Click maximize, restore, minimize and close; assert real window states/visibility. Inspect edge/corner hit regions and verify disabling when maximized.
- [x] Configure the verified Aether build directory, build `tst_window_chrome`, and run it offscreen. Expect missing component failure before implementation.
- [x] Implement controls as accessible ToolButtons calling `showMinimized()`, `showMaximized()`/`showNormal()`, and `close()`. Implement eight thin resize regions calling `startSystemResize(edges)` only while windowed.
- [x] Set `flags: Qt.Window | Qt.FramelessWindowHint` in Main; place toolbar above tabs, add resize handles above content. Put controls at the end of toolbar; a background MouseArea delegates `startSystemMove()` and double-click maximization while child controls retain input priority.
- [x] Run window chrome tests; build Explorer and run `real_main_qml` and existing QML checks. Review diff and commit only affected files.

## Review focus

Check close uses the existing closing event; maximize button reflects restored state; fullscreen/maximized windows do not expose resize handles; drag background does not cover interactive children; no duplicate external decoration; minimum-size toolbar fits; unrelated working tree modifications remain outside the commit.

## Verification and final review

- Build: astrea-explorer, tst_window_chrome and tst_real_main_qml succeeded in the stable Aether build directory.
- CTest: window_chrome and real_main_qml passed, with no skips. Window chrome covers clicks, keyboard focus across maximize/restore, and eight resize regions in normal/maximized/fullscreen states.
- Existing QML checks: 46 passed. New QML components: qmllint passed without diagnostics. git diff --check passed.
- Final review: self-review, because the user prohibits subagents. Checked overlay ordering, popup priority, tab placement, minimum toolbar width, and preservation of the existing closing lifecycle.
- Review fix: kept the Repeater model stable so maximizing does not destroy the focused button. The keyboard regression test failed before the fix and passed afterward.
- Validation is offscreen. System move/resize is delegated to Qt and still needs interactive confirmation in the user's compositor.
- Unrelated .gitignore and explorer_application.cpp edits are excluded from this commit.
