# Explorer integrated window controls

Approved in chat on 2026-10-24, including autonomous implementation and verification.

Integrate compact Finder-style minimize, maximize/restore, and close controls into the right end of Explorer's existing 56px toolbar. Use yellow, green, and red circles with accessible names, keyboard focus, and tooltips. Keep the toolbar above the tab strip so the controls remain at the top right when several tabs are open.

Use a frameless application window. Empty toolbar space starts a system move; double click toggles maximized state. Delegate movement and edge/corner resizing to Qt's system window operations. Resize handles must be inactive when maximized or fullscreen. Preserve the existing minimum size and closing lifecycle.

Separate the small window control and resize components from the large toolbar and Main.qml. The controls operate on the owning window; toolbar colors follow Explorer's theme. Existing file actions, search, location editing, and tab drag handlers retain priority over background window dragging.

Validate real button input and window state transitions with Qt Quick runtime tests, including resizing hit regions and maximized-state disabling. Build and test only under /mnt/Aether/Desktop/GitHub/Orbit-build. Work on main, preserve pre-existing modifications, and commit only this change.
