# WindowControls

Reusable client-side window controls for applications importing `Astrea.Components 1.0`.

```qml
import Astrea.Components 1.0 as UI

UI.WindowControls {
    targetWindow: applicationWindow // Defaults to the containing window.
}
```

The group is 66 × 28 logical pixels with 16px theme artwork, 22px adjacent hit areas, tooltips, accessible names, and keyboard activation. Hovering the group reveals the theme symbols; inactive windows use the theme's inactive assets. Maximizing preserves keyboard focus. The close action calls `Window.close()` so application closing handlers remain authoritative.

The default SVGs are the original MacTahoe-Dark decoration assets used by the desktop compositor. Their provenance is retained in `assets/window-controls/MacTahoe-Dark/NOTICE`. The `themeDirectory` URL can select another asset directory with the same action/state filenames. `focusColor` can follow the application's theme.

This component owns only the three controls. Applications continue to own toolbar placement, window movement, and resize regions.
