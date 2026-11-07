//! Defaults, normalization and change detection for the persisted Qt projection.
use crate::directory_index_ffi::ExplorerDirectoryKey;

const SHOW_PREVIEW: u32 = 1 << 0;
const PREVIEWS_ENABLED: u32 = 1 << 1;
const SORT_ASCENDING: u32 = 1 << 2;
const SHOW_HIDDEN: u32 = 1 << 3;
const FOLDERS_FIRST: u32 = 1 << 4;
const GROUPING_ENABLED: u32 = 1 << 5;
const CURRENT_PATH: u32 = 1 << 6;
const VIEW_MODE: u32 = 1 << 7;
const SORT_FIELD: u32 = 1 << 8;
const AUTO_MOUNT: u32 = 1 << 9;
const FAVORITES: u32 = 1 << 10;
const HIDDEN_FAVORITES: u32 = 1 << 11;
const ZOOM: u32 = 1 << 12;
const BOOLS: u32 = SHOW_PREVIEW
    | PREVIEWS_ENABLED
    | SORT_ASCENDING
    | SHOW_HIDDEN
    | FOLDERS_FIRST
    | GROUPING_ENABLED;
const DEFAULT_ZOOM: f64 = 1.0;

#[repr(C)]
pub struct SettingsView {
    current_path: ExplorerDirectoryKey,
    view_mode: ExplorerDirectoryKey,
    sort_field: ExplorerDirectoryKey,
    auto_mount: ExplorerDirectoryKey,
    favorites: ExplorerDirectoryKey,
    hidden_favorites: ExplorerDirectoryKey,
    zoom: f64,
    flags: u32,
}

#[repr(C)]
pub struct SettingsChange {
    zoom: f64,
    changed: u32,
}

fn view(units: &[u16]) -> ExplorerDirectoryKey {
    ExplorerDirectoryKey {
        data: units.as_ptr(),
        len: units.len(),
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_settings_defaults() -> SettingsView {
    const LIST: &[u16] = &[108, 105, 115, 116]; // list
    const NAME: &[u16] = &[110, 97, 109, 101]; // name
    const EMPTY_JSON: &[u16] = &[91, 93]; // []
    SettingsView {
        current_path: view(&[]),
        view_mode: view(LIST),
        sort_field: view(NAME),
        auto_mount: view(EMPTY_JSON),
        favorites: view(EMPTY_JSON),
        hidden_favorites: view(EMPTY_JSON),
        zoom: DEFAULT_ZOOM,
        flags: PREVIEWS_ENABLED | SORT_ASCENDING | FOLDERS_FIRST | GROUPING_ENABLED,
    }
}

fn normalize_zoom(value: f64) -> f64 {
    if value.is_nan() {
        DEFAULT_ZOOM
    } else {
        value.clamp(0.75, 2.0)
    }
}

fn close_zoom(old: f64, new: f64) -> bool {
    old.is_finite() && (old - new).abs() * 1.0e12 <= old.abs().min(new.abs())
}

/// # Safety
/// Views and their UTF-16 ranges are readable for the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_settings_compare(
    before: *const SettingsView,
    after: *const SettingsView,
) -> SettingsChange {
    let (before, after) = unsafe { (&*before, &*after) };
    let mut changed = (before.flags ^ after.flags) & BOOLS;
    for (bit, left, right) in [
        (CURRENT_PATH, &before.current_path, &after.current_path),
        (VIEW_MODE, &before.view_mode, &after.view_mode),
        (SORT_FIELD, &before.sort_field, &after.sort_field),
        (AUTO_MOUNT, &before.auto_mount, &after.auto_mount),
        (FAVORITES, &before.favorites, &after.favorites),
        (
            HIDDEN_FAVORITES,
            &before.hidden_favorites,
            &after.hidden_favorites,
        ),
    ] {
        let (left, right) = unsafe { (left.units(), right.units()) };
        if left != right {
            changed |= bit;
        }
    }

    let zoom = normalize_zoom(after.zoom);
    // Never retain an invalid persisted value just because it is close to a bound.
    let zoom = if (0.75..=2.0).contains(&before.zoom) && close_zoom(before.zoom, zoom) {
        before.zoom
    } else {
        changed |= ZOOM;
        zoom
    };
    SettingsChange { zoom, changed }
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_settings_zoom_step(current: f64, operation: u8) -> f64 {
    match operation {
        1 => current + 0.1,
        2 => current - 0.1,
        _ => DEFAULT_ZOOM,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn comparison_reports_only_changed_fields_and_keeps_native_path_identity() {
        let mut before = explorer_settings_defaults();
        let mut after = explorer_settings_defaults();
        before.current_path = view(&[0xd800]);
        after.current_path = view(&[0xd801]);
        after.flags ^= PREVIEWS_ENABLED | SORT_ASCENDING;
        after.zoom += 1e-14;
        let change = unsafe { explorer_settings_compare(&before, &after) };
        assert_eq!(
            change.changed,
            CURRENT_PATH | PREVIEWS_ENABLED | SORT_ASCENDING
        );
        assert_eq!(change.zoom, DEFAULT_ZOOM);
    }

    #[test]
    fn comparison_repairs_invalid_persisted_zoom_and_nan_requests() {
        let mut before = explorer_settings_defaults();
        before.zoom = 9.0;
        let change = unsafe { explorer_settings_compare(&before, &before) };
        assert_eq!(change.changed, ZOOM);
        assert_eq!(change.zoom, 2.0);
        let mut after = explorer_settings_defaults();
        after.zoom = f64::NAN;
        let change = unsafe { explorer_settings_compare(&before, &after) };
        assert_eq!(change.changed, ZOOM);
        assert_eq!(change.zoom, DEFAULT_ZOOM);
    }
}
