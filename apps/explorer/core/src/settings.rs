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

enum StoredValue {
    Text(Vec<u16>),
    Bool(bool),
    Number(f64),
}

pub struct StoredSettings {
    text: [Vec<u16>; 6],
    flags: u32,
    zoom: f64,
}

const TEXT_KEYS: [&str; 6] = [
    "currentPath",
    "viewMode",
    "sortField",
    "autoMountDeviceIdsJson",
    "sidebarFavoritesJson",
    "sidebarHiddenDefaultFavoritesJson",
];
const BOOL_KEYS: [(&str, u32); 6] = [
    ("showPreview", SHOW_PREVIEW),
    ("previewsEnabled", PREVIEWS_ENABLED),
    ("sortAsc", SORT_ASCENDING),
    ("showHidden", SHOW_HIDDEN),
    ("foldersFirst", FOLDERS_FIRST),
    ("groupingEnabled", GROUPING_ENABLED),
];

fn read_settings(mut read: impl FnMut(&str, u8) -> Option<StoredValue>) -> StoredSettings {
    let defaults = explorer_settings_defaults();
    let mut state = StoredSettings {
        text: [
            defaults.current_path,
            defaults.view_mode,
            defaults.sort_field,
            defaults.auto_mount,
            defaults.favorites,
            defaults.hidden_favorites,
        ]
        .map(|value| unsafe { value.units() }.unwrap_or_default().to_vec()),
        flags: defaults.flags,
        zoom: defaults.zoom,
    };
    for (index, key) in TEXT_KEYS.iter().enumerate() {
        if let Some(StoredValue::Text(value)) = read(key, 0) {
            state.text[index] = value;
        }
    }
    for (key, bit) in BOOL_KEYS {
        if let Some(StoredValue::Bool(value)) = read(key, 1) {
            if value {
                state.flags |= bit;
            } else {
                state.flags &= !bit;
            }
        }
    }
    if let Some(StoredValue::Number(value)) = read("zoomLevel", 2) {
        state.zoom = value;
    }
    state
}

impl StoredSettings {
    fn view(&self) -> SettingsView {
        SettingsView {
            current_path: view(&self.text[0]),
            view_mode: view(&self.text[1]),
            sort_field: view(&self.text[2]),
            auto_mount: view(&self.text[3]),
            favorites: view(&self.text[4]),
            hidden_favorites: view(&self.text[5]),
            zoom: self.zoom,
            flags: self.flags,
        }
    }
}

type ReadSetting = unsafe extern "C" fn(
    *mut std::ffi::c_void,
    *const std::ffi::c_char,
    u8,
    *mut ExplorerDirectoryKey,
    *mut bool,
    *mut f64,
) -> bool;
type WriteSetting = unsafe extern "C" fn(
    *mut std::ffi::c_void,
    *const std::ffi::c_char,
    u8,
    ExplorerDirectoryKey,
    bool,
    f64,
);

/// # Safety
/// The callback and its context remain live during this call. String views must
/// remain readable until the callback is invoked again.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_settings_load(
    context: *mut std::ffi::c_void,
    read: ReadSetting,
) -> *mut StoredSettings {
    std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| {
        let state = read_settings(|key, kind| {
            let key = std::ffi::CString::new(key).ok()?;
            let mut text = view(&[]);
            let mut boolean = false;
            let mut number = 0.0;
            // SAFETY: callback context and output slots are live for the call.
            if !unsafe {
                read(
                    context,
                    key.as_ptr(),
                    kind,
                    &mut text,
                    &mut boolean,
                    &mut number,
                )
            } {
                return None;
            }
            match kind {
                0 => Some(StoredValue::Text(unsafe { text.units() }.ok()?.to_vec())),
                1 => Some(StoredValue::Bool(boolean)),
                2 => Some(StoredValue::Number(number)),
                _ => None,
            }
        });
        Box::into_raw(Box::new(state))
    }))
    .unwrap_or(std::ptr::null_mut())
}

/// # Safety
/// `state` is live; returned text views borrow it.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_settings_loaded_view(state: &StoredSettings) -> SettingsView {
    state.view()
}

/// # Safety
/// Consume a live state exactly once, or pass null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_settings_loaded_free(state: *mut StoredSettings) {
    if !state.is_null() {
        drop(unsafe { Box::from_raw(state) });
    }
}

/// # Safety
/// View and nested strings are readable, and the callback must not retain views
/// or unwind; it runs synchronously with the supplied context.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_settings_save(
    settings: *const SettingsView,
    context: *mut std::ffi::c_void,
    write: WriteSetting,
) -> bool {
    std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| {
        if settings.is_null() {
            return false;
        }
        let settings = unsafe { &*settings };
        let strings = [
            &settings.current_path,
            &settings.view_mode,
            &settings.sort_field,
            &settings.auto_mount,
            &settings.favorites,
            &settings.hidden_favorites,
        ];
        let Some(strings) = strings
            .iter()
            .map(|s| unsafe { s.units() }.ok())
            .collect::<Option<Vec<_>>>()
        else {
            return false;
        };
        for (index, key) in TEXT_KEYS.iter().enumerate() {
            let Ok(key) = std::ffi::CString::new(*key) else {
                return false;
            };
            unsafe { write(context, key.as_ptr(), 0, view(strings[index]), false, 0.0) };
        }
        for (key, bit) in BOOL_KEYS {
            let Ok(key) = std::ffi::CString::new(key) else {
                return false;
            };
            unsafe {
                write(
                    context,
                    key.as_ptr(),
                    1,
                    view(&[]),
                    settings.flags & bit != 0,
                    0.0,
                )
            };
        }
        let key = c"zoomLevel";
        unsafe { write(context, key.as_ptr(), 2, view(&[]), false, settings.zoom) };
        true
    }))
    .unwrap_or(false)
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
    fn persisted_settings_keep_defaults_and_read_typed_fields() {
        let result = read_settings(|key, _kind| match key {
            "currentPath" => Some(StoredValue::Text(vec![0xd800, 65])),
            "sortAsc" => Some(StoredValue::Bool(false)),
            "showPreview" => Some(StoredValue::Bool(true)),
            "zoomLevel" => Some(StoredValue::Number(5.0)),
            _ => None,
        });
        assert_eq!(result.text[0], vec![0xd800, 65]);
        assert_eq!(result.text[1], "list".encode_utf16().collect::<Vec<_>>());
        assert_eq!(result.flags & SHOW_PREVIEW, SHOW_PREVIEW);
        assert_eq!(result.flags & SORT_ASCENDING, 0);
        assert_eq!(result.flags & FOLDERS_FIRST, FOLDERS_FIRST);
        assert_eq!(result.zoom, 5.0);
    }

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
