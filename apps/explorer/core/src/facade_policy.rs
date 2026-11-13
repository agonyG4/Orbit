//! Directory metrics projection and trash routing policy for the Explorer facade.
use crate::directory_index_ffi::ExplorerDirectoryKey;

#[derive(Default)]
pub struct UiState {
    show_preview: bool,
    open_with_path: Vec<u16>,
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_facade_ui_state_new() -> *mut UiState {
    Box::into_raw(Box::default())
}

/// # Safety
/// State must be null or a live allocation consumed exactly once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_ui_state_free(state: *mut UiState) {
    if !state.is_null() {
        drop(unsafe { Box::from_raw(state) });
    }
}

/// # Safety
/// State is live and shared without concurrent mutation.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_ui_state_show_preview(state: &UiState) -> bool {
    state.show_preview
}

/// # Safety
/// State is live and exclusively accessed.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_ui_state_set_show_preview(
    state: &mut UiState,
    value: bool,
) -> bool {
    if state.show_preview == value {
        return false;
    }
    state.show_preview = value;
    true
}

/// # Safety
/// State is live; path is borrowed until its next mutation or free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_ui_state_open_with_path(
    state: &UiState,
) -> ExplorerDirectoryKey {
    ExplorerDirectoryKey {
        data: state.open_with_path.as_ptr(),
        len: state.open_with_path.len(),
    }
}

/// # Safety
/// State is live and exclusively accessed; input is readable for this call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_ui_state_set_open_with_path(
    state: &mut UiState,
    path: ExplorerDirectoryKey,
) -> bool {
    let Ok(path) = (unsafe { path.units() }) else {
        return false;
    };
    if state.open_with_path == path {
        return false;
    }
    state.open_with_path.clear();
    state.open_with_path.extend_from_slice(path);
    true
}

#[derive(Default)]
pub struct DialogState {
    active: bool,
    mode: Vec<u16>,
    patterns: Vec<Vec<u16>>,
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_facade_dialog_new() -> *mut DialogState {
    Box::into_raw(Box::new(DialogState {
        mode: "browse".encode_utf16().collect(),
        ..Default::default()
    }))
}

/// # Safety
/// State must be null or a live allocation consumed exactly once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_dialog_free(state: *mut DialogState) {
    if !state.is_null() {
        drop(unsafe { Box::from_raw(state) });
    }
}

/// # Safety
/// State is live and shared without concurrent mutation.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_dialog_active(state: &DialogState) -> bool {
    state.active
}

/// # Safety
/// State is live; mode is borrowed until its next mutation or free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_dialog_mode(state: &DialogState) -> ExplorerDirectoryKey {
    ExplorerDirectoryKey {
        data: state.mode.as_ptr(),
        len: state.mode.len(),
    }
}

/// # Safety
/// State is live and shared without concurrent mutation.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_dialog_pattern_count(state: &DialogState) -> usize {
    state.patterns.len()
}

/// # Safety
/// State is live; the selected pattern is borrowed until its next mutation or free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_dialog_pattern(
    state: &DialogState,
    index: usize,
) -> ExplorerDirectoryKey {
    state.patterns.get(index).map_or(
        ExplorerDirectoryKey {
            data: std::ptr::null(),
            len: 0,
        },
        |v| ExplorerDirectoryKey {
            data: v.as_ptr(),
            len: v.len(),
        },
    )
}

/// # Safety
/// State is live and exclusively accessed; input is readable for this call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_dialog_set_active(
    state: &mut DialogState,
    active: bool,
) -> bool {
    if state.active == active {
        return false;
    }
    state.active = active;
    true
}

/// # Safety
/// State is live and exclusively accessed; input is readable for this call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_dialog_set_mode(
    state: &mut DialogState,
    mode: ExplorerDirectoryKey,
) -> bool {
    let Ok(mode) = (unsafe { mode.units() }) else {
        return false;
    };
    if state.mode == mode {
        return false;
    }
    state.mode.clear();
    state.mode.extend_from_slice(mode);
    true
}

/// # Safety
/// State is live and exclusively accessed; descriptors and their ranges are readable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_dialog_set_patterns(
    state: &mut DialogState,
    patterns: *const ExplorerDirectoryKey,
    count: usize,
) -> bool {
    let Some(patterns) = (unsafe { crate::backend_protocol::array(patterns, count) }) else {
        return false;
    };
    let Some(patterns) = patterns
        .iter()
        .map(|p| unsafe { p.units().ok().map(<[u16]>::to_vec) })
        .collect::<Option<Vec<_>>>()
    else {
        return false;
    };
    if state.patterns == patterns {
        return false;
    }
    state.patterns = patterns;
    true
}

/// # Safety
/// State and input ranges are live/readable for this call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_dialog_state_matches(
    state: &DialogState,
    is_directory: bool,
    name: ExplorerDirectoryKey,
) -> bool {
    if is_directory || state.patterns.is_empty() {
        return true;
    }
    let Ok(name) = (unsafe { name.units() }) else {
        return false;
    };
    crate::dialog_filter::matches_patterns(is_directory, name, &state.patterns)
}

fn qt_file_path(base: &[u16], name: &[u16]) -> Vec<u16> {
    let slash = u16::from(b'/');
    if name.first() == Some(&slash) || name.starts_with(&[u16::from(b':'), slash]) {
        return name.to_vec();
    }
    let mut path = Vec::with_capacity(base.len() + name.len() + 1);
    if base.is_empty() {
        path.push(u16::from(b'.'));
    } else {
        path.extend_from_slice(base);
    }
    if path.len() > 1 && path.last() == Some(&slash) {
        path.pop();
    }
    if !name.is_empty() && path.last() != Some(&slash) {
        path.push(slash);
    }
    path.extend_from_slice(name);
    path
}

/// # Safety
/// Both input ranges must be readable and output must hold `capacity` units.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_join_path(
    base: ExplorerDirectoryKey,
    name: ExplorerDirectoryKey,
    output: *mut u16,
    capacity: usize,
) -> usize {
    let (Ok(base), Ok(name)) = (unsafe { base.units() }, unsafe { name.units() }) else {
        return usize::MAX;
    };
    let path = qt_file_path(base, name);
    if capacity >= path.len() && !output.is_null() && !path.is_empty() {
        // SAFETY: the caller provides enough writable UTF-16 units.
        unsafe { std::ptr::copy_nonoverlapping(path.as_ptr(), output, path.len()) };
    }
    path.len()
}

/// # Safety
/// The input is readable, and the callback must not retain it or unwind.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_path_exists(
    path: ExplorerDirectoryKey,
    qt_exists: Option<unsafe extern "C" fn(*mut std::ffi::c_void, ExplorerDirectoryKey) -> bool>,
    context: *mut std::ffi::c_void,
) -> bool {
    let Ok(units) = (unsafe { path.units() }) else {
        return false;
    };
    if units.is_empty() {
        return false;
    }
    let decoded = String::from_utf16(units);
    if units[0] == u16::from(b':') || units.contains(&0) || decoded.is_err() {
        return qt_exists.is_some_and(|callback| unsafe { callback(context, path) });
    }
    decoded.is_ok_and(|path| std::fs::metadata(path).is_ok())
}

fn facade_path(
    kind: u8,
    runtime: &[u16],
    uid: &[u16],
    xdg_data: &[u16],
    home: &[u16],
) -> Option<Vec<u16>> {
    match kind {
        0 => {
            let base = if runtime.is_empty() {
                let mut fallback = u16s("/run/user/");
                fallback.extend_from_slice(uid);
                fallback
            } else {
                runtime.to_vec()
            };
            Some(qt_file_path(&base, &u16s("gvfs")))
        }
        1 | 2 => {
            let data_home = if xdg_data.starts_with(&[u16::from(b'/')]) {
                xdg_data.to_vec()
            } else {
                qt_file_path(home, &u16s(".local/share"))
            };
            let trash = qt_file_path(&data_home, &u16s("Trash"));
            let leaf = if kind == 1 {
                u16s("files")
            } else {
                u16s("info")
            };
            Some(qt_file_path(&trash, &leaf))
        }
        _ => None,
    }
}

/// Returns the required UTF-16 output length, or `usize::MAX` for invalid input.
/// When capacity is sufficient, writes the path into the caller's buffer.
/// # Safety
/// Inputs must be readable; output must be writable for `capacity` units.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_path(
    kind: u8,
    runtime: ExplorerDirectoryKey,
    uid: ExplorerDirectoryKey,
    xdg_data: ExplorerDirectoryKey,
    home: ExplorerDirectoryKey,
    output: *mut u16,
    capacity: usize,
) -> usize {
    let (Ok(runtime), Ok(uid), Ok(xdg_data), Ok(home)) = (
        unsafe { runtime.units() },
        unsafe { uid.units() },
        unsafe { xdg_data.units() },
        unsafe { home.units() },
    ) else {
        return usize::MAX;
    };
    let Some(path) = facade_path(kind, runtime, uid, xdg_data, home) else {
        return usize::MAX;
    };
    if capacity < path.len() || (output.is_null() && !path.is_empty()) {
        return path.len();
    }
    if !path.is_empty() {
        // SAFETY: caller promises an output range of `capacity` writable units.
        unsafe { std::ptr::copy_nonoverlapping(path.as_ptr(), output, path.len()) };
    }
    path.len()
}

#[derive(Default)]
pub struct Actions {
    appimage: bool,
    wallpaper: bool,
}

impl Actions {
    fn start(&mut self, kind: u8, available: bool) -> bool {
        if !available {
            return false;
        }
        match kind {
            0 => self.appimage = true,
            1 => self.wallpaper = true,
            _ => return false,
        }
        true
    }
    fn complete_install(&mut self, operation: &[u8]) -> bool {
        if operation != b"install-appimage" {
            return false;
        }
        self.appimage = false;
        true
    }
    fn complete_wallpaper(&mut self) {
        self.wallpaper = false;
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_facade_actions_new() -> *mut Actions {
    Box::into_raw(Box::new(Actions::default()))
}

/// # Safety
/// State is null or a live allocation consumed exactly once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_actions_free(state: *mut Actions) {
    if !state.is_null() {
        drop(unsafe { Box::from_raw(state) });
    }
}

/// # Safety
/// State is live and exclusively accessed.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_actions_start(
    state: &mut Actions,
    kind: u8,
    available: bool,
) -> bool {
    state.start(kind, available)
}

/// # Safety
/// State is live and exclusively accessed; operation is readable for the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_actions_complete_install(
    state: &mut Actions,
    operation: crate::ExplorerCoreString,
) -> bool {
    unsafe { crate::backend_protocol::array(operation.data, operation.len) }
        .is_some_and(|operation| state.complete_install(operation))
}

/// # Safety
/// State is live and exclusively accessed.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_actions_complete_wallpaper(state: &mut Actions) {
    state.complete_wallpaper();
}

/// # Safety
/// State is live and shared without concurrent mutation.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_actions_running(state: &Actions, kind: u8) -> bool {
    match kind {
        0 => state.appimage,
        1 => state.wallpaper,
        _ => false,
    }
}

type SelectedName = unsafe extern "C" fn(*mut std::ffi::c_void, i32) -> ExplorerDirectoryKey;

/// # Safety
/// Selected must be readable. The callback must return a readable key valid
/// until the next call and must not unwind.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_selected_item_index(
    selected: ExplorerDirectoryKey,
    rows: i32,
    name: SelectedName,
    context: *mut std::ffi::c_void,
) -> i32 {
    let Ok(selected) = (unsafe { selected.units() }) else {
        return -1;
    };
    if selected.is_empty() {
        return -1;
    }
    (0..rows)
        .find(|&row| {
            let candidate = unsafe { name(context, row) };
            unsafe { candidate.units() }.is_ok_and(|candidate| candidate == selected)
        })
        .unwrap_or(-1)
}

#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct Counts {
    bytes: i64,
    file_count: i64,
    directory_count: i64,
    unreadable_count: i64,
    scanned_entry_count: i64,
}

#[derive(Default)]
pub struct ModelRevision(i32);

impl ModelRevision {
    fn advance(&mut self) -> i32 {
        self.0 = self.0.wrapping_add(1);
        self.0
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_facade_model_revision_new() -> *mut ModelRevision {
    Box::into_raw(Box::default())
}

/// # Safety
/// State is null or a live allocation consumed exactly once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_model_revision_free(state: *mut ModelRevision) {
    if !state.is_null() {
        drop(unsafe { Box::from_raw(state) });
    }
}

/// # Safety
/// State is live and exclusively accessed.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_model_revision_advance(state: &mut ModelRevision) -> i32 {
    state.advance()
}

/// # Safety
/// State is live and shared without concurrent mutation.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_model_revision_value(state: &ModelRevision) -> i32 {
    state.0
}

#[derive(Default)]
pub struct Metrics {
    epoch: u64,
    awaiting_start: bool,
    id: u64,
    running: bool,
    state: Vec<u16>,
    counts: Counts,
    error: Vec<u16>,
}

fn u16s(value: &str) -> Vec<u16> {
    value.encode_utf16().collect()
}

impl Metrics {
    fn prepare(&mut self, has_paths: bool) -> u64 {
        let epoch = self.epoch.wrapping_add(1);
        *self = Self {
            epoch,
            awaiting_start: has_paths,
            ..Self::default()
        };
        if has_paths {
            self.state = u16s("running");
        } else {
            self.fail(&u16s("directory metrics requires at least one path"));
        }
        epoch
    }

    fn can_start(&self, epoch: u64) -> bool {
        self.awaiting_start && self.epoch == epoch
    }

    fn started(&mut self, epoch: u64, id: u64, service: bool) -> bool {
        if !self.can_start(epoch) {
            return false;
        }
        self.awaiting_start = false;
        if !service {
            self.fail(&u16s("directory metrics service is unavailable"));
        } else if id == 0 {
            self.fail(&u16s("could not start directory metrics"));
        } else {
            self.id = id;
            self.running = true;
        }
        true
    }

    fn accepts(&self, id: u64) -> bool {
        self.running && id == self.id
    }

    fn update(
        &mut self,
        id: u64,
        finished: bool,
        state: &[u16],
        counts: Counts,
        error: &[u16],
    ) -> bool {
        if !self.accepts(id) {
            return false;
        }
        self.running = !finished;
        self.state.clear();
        self.state.extend_from_slice(state);
        self.counts = counts;
        self.error.clear();
        if finished {
            self.error.extend_from_slice(error);
        }
        true
    }

    fn fail(&mut self, error: &[u16]) {
        self.running = false;
        self.state = u16s("failed");
        self.error.clear();
        self.error.extend_from_slice(error);
    }
}

fn virtual_trash(path: &[u16]) -> bool {
    path.iter().copied().eq("trash://".encode_utf16())
        || path.iter().copied().eq("trash:///".encode_utf16())
}

fn is_trash(mut path: &[u16], files: &[u16]) -> bool {
    if virtual_trash(path) {
        return true;
    }
    while path.len() > 1 && path.last() == Some(&u16::from(b'/')) {
        path = &path[..path.len() - 1];
    }
    path == files
}

fn trash_completion(operation: &[u8]) -> u8 {
    match operation {
        b"empty-trash" => 1,
        b"trash" | b"restore-trash" | b"delete-permanently" => 2,
        _ => 0,
    }
}

fn completed_item(status: &[u8]) -> bool {
    matches!(status, b"trashed" | b"restored" | b"deleted")
}

#[repr(C)]
pub struct TrashItem {
    status: ExplorerDirectoryKey,
    path: ExplorerDirectoryKey,
}

/// # Safety
/// Descriptors and strings must be readable; indices must hold count entries, and
/// clear_selection must be writable. All output ranges must be separate from input.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_trash_selection(
    items: *const TrashItem,
    count: usize,
    ok: bool,
    indices: *mut usize,
    clear_selection: *mut bool,
) -> usize {
    if clear_selection.is_null()
        || count > isize::MAX as usize / size_of::<TrashItem>()
        || count > isize::MAX as usize / size_of::<usize>()
        || (count != 0 && (items.is_null() || indices.is_null()))
    {
        return usize::MAX;
    }
    let items = if count == 0 {
        &[]
    } else {
        unsafe { std::slice::from_raw_parts(items, count) }
    };
    let mut selected = Vec::new();
    for (index, item) in items.iter().enumerate() {
        let (Ok(status), Ok(path)) = (unsafe { item.status.units() }, unsafe { item.path.units() })
        else {
            return usize::MAX;
        };
        if !path.is_empty()
            && ["trashed", "restored", "deleted"]
                .iter()
                .any(|s| s.encode_utf16().eq(status.iter().copied()))
        {
            selected.push(index);
        }
    }
    for (i, index) in selected.iter().enumerate() {
        unsafe { indices.add(i).write(*index) };
    }
    unsafe { clear_selection.write(ok && selected.is_empty()) };
    selected.len()
}

#[repr(C)]
pub struct MetricsView {
    id: u64,
    running: bool,
    state: ExplorerDirectoryKey,
    counts: Counts,
    error: ExplorerDirectoryKey,
}

fn view(path: &[u16]) -> ExplorerDirectoryKey {
    ExplorerDirectoryKey {
        data: path.as_ptr(),
        len: path.len(),
    }
}

/// Allocate a metrics state for one Qt facade.
#[unsafe(no_mangle)]
pub extern "C" fn explorer_facade_metrics_new() -> *mut Metrics {
    Box::into_raw(Box::new(Metrics::default()))
}

/// # Safety
/// State must be live and owned by this call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_metrics_free(state: *mut Metrics) {
    drop(unsafe { Box::from_raw(state) });
}

/// # Safety
/// State must be live; strings are borrowed until the next mutation or free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_metrics_view(state: *const Metrics) -> MetricsView {
    let state = unsafe { &*state };
    MetricsView {
        id: state.id,
        running: state.running,
        state: view(&state.state),
        counts: state.counts,
        error: view(&state.error),
    }
}

/// # Safety
/// State must be live and exclusively accessible.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_metrics_prepare(
    state: *mut Metrics,
    has_paths: bool,
) -> u64 {
    unsafe { &mut *state }.prepare(has_paths)
}

/// # Safety
/// State must be live and readable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_metrics_can_start(
    state: *const Metrics,
    epoch: u64,
) -> bool {
    unsafe { &*state }.can_start(epoch)
}

/// # Safety
/// State must be live and exclusively accessible.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_metrics_started(
    state: *mut Metrics,
    epoch: u64,
    id: u64,
    service: bool,
) -> bool {
    unsafe { &mut *state }.started(epoch, id, service)
}

/// # Safety
/// State must be live and readable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_metrics_accepts(state: *const Metrics, id: u64) -> bool {
    unsafe { &*state }.accepts(id)
}

/// # Safety
/// State must be live and exclusively accessible. Inputs are readable and do not alias state.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_metrics_update(
    state: *mut Metrics,
    id: u64,
    finished: bool,
    label: ExplorerDirectoryKey,
    counts: Counts,
    error: ExplorerDirectoryKey,
) -> bool {
    let (Ok(label), Ok(error)) = (unsafe { label.units() }, unsafe { error.units() }) else {
        return false;
    };
    unsafe { &mut *state }.update(id, finished, label, counts, error)
}

/// # Safety
/// State must be live and exclusively accessible. Error is readable and does not alias state.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_metrics_failed(
    state: *mut Metrics,
    id: u64,
    error: ExplorerDirectoryKey,
) -> bool {
    let Ok(error) = (unsafe { error.units() }) else {
        return false;
    };
    let state = unsafe { &mut *state };
    if !state.accepts(id) {
        return false;
    }
    state.fail(error);
    true
}

/// # Safety
/// Path must be readable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_trash_uses_xdg(path: ExplorerDirectoryKey) -> bool {
    unsafe { path.units() }.is_ok_and(|path| path.starts_with(&[u16::from(b'/')]))
}

/// # Safety
/// Both paths must be readable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_is_trash(
    path: ExplorerDirectoryKey,
    files: ExplorerDirectoryKey,
) -> bool {
    let (Ok(path), Ok(files)) = (unsafe { path.units() }, unsafe { files.units() }) else {
        return false;
    };
    is_trash(path, files)
}

/// # Safety
/// Path must be readable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_is_virtual_trash(path: ExplorerDirectoryKey) -> bool {
    unsafe { path.units() }.is_ok_and(virtual_trash)
}

/// # Safety
/// Operation must be a readable byte string, or null with length zero.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_trash_completion(data: *const u8, len: usize) -> u8 {
    if data.is_null() || len == 0 || len > isize::MAX as usize {
        return 0;
    }
    trash_completion(unsafe { std::slice::from_raw_parts(data, len) })
}

/// # Safety
/// Status must be a readable byte string, or null with length zero.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_trash_item_completed(data: *const u8, len: usize) -> bool {
    if data.is_null() || len == 0 || len > isize::MAX as usize {
        return false;
    }
    completed_item(unsafe { std::slice::from_raw_parts(data, len) })
}

/// Select the backend operation for the current view and selection.
#[unsafe(no_mangle)]
pub extern "C" fn explorer_facade_trash_action(
    in_trash: bool,
    restore: bool,
    has_selection: bool,
) -> u8 {
    match (in_trash, restore, has_selection) {
        (_, _, false) | (false, true, true) => 0,
        (false, false, true) => 1,
        (true, false, true) => 2,
        (true, true, true) => 3,
    }
}

/// # Safety
/// Paths must reference count readable, aligned descriptors.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_trash_has_metadata(
    paths: *const ExplorerDirectoryKey,
    count: usize,
) -> bool {
    if paths.is_null()
        || count == 0
        || count > isize::MAX as usize / size_of::<ExplorerDirectoryKey>()
    {
        return false;
    }
    unsafe { std::slice::from_raw_parts(paths, count) }
        .iter()
        .any(|path| path.len != 0)
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_facade_record_recent(
    has_path: bool,
    recent: bool,
    trash: bool,
    dialog: bool,
) -> bool {
    has_path && !recent && !trash && !dialog
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_facade_restore_metadata(has_row: bool, has_metadata: bool) -> bool {
    has_row && has_metadata
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_facade_drop_path(
    local_url: bool,
    no_scheme: bool,
    has_text: bool,
) -> u8 {
    if local_url {
        1
    } else if no_scheme && has_text {
        2
    } else {
        0
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn model_revision_advances_only_when_requested_and_wraps_like_an_int_counter() {
        let mut revision = ModelRevision::default();
        assert_eq!(revision.0, 0);
        assert_eq!(revision.advance(), 1);
        assert_eq!(revision.advance(), 2);
        revision.0 = i32::MAX;
        assert_eq!(revision.advance(), i32::MIN);
    }

    #[test]
    fn facade_paths_match_qt_file_path_joining_and_xdg_fallback() {
        assert_eq!(
            facade_path(0, &u16s("/run/user/1000/"), &[], &[], &[]).unwrap(),
            u16s("/run/user/1000/gvfs")
        );
        assert_eq!(
            facade_path(0, &[], &u16s("1000"), &[], &[]).unwrap(),
            u16s("/run/user/1000/gvfs")
        );
        assert_eq!(
            facade_path(1, &[], &[], &u16s("relative"), &u16s("/home/é")).unwrap(),
            u16s("/home/é/.local/share/Trash/files")
        );
        assert_eq!(
            facade_path(1, &[], &[], &[], &[]).unwrap(),
            u16s("./.local/share/Trash/files")
        );
        assert_eq!(
            facade_path(2, &[], &[], &u16s("/data/"), &[]).unwrap(),
            u16s("/data/Trash/info")
        );
        assert!(facade_path(3, &[], &[], &[], &[]).is_none());
    }

    #[test]
    fn facade_actions_follow_service_starts_and_matching_completions() {
        let mut state = Actions::default();
        assert!(!state.start(0, false));
        assert!(!state.appimage);
        assert!(state.start(0, true));
        assert!(state.start(1, true));
        assert!(state.appimage && state.wallpaper);
        assert!(!state.complete_install(b"unrelated"));
        assert!(state.appimage);
        assert!(state.complete_install(b"install-appimage"));
        assert!(!state.appimage && state.wallpaper);
        state.complete_wallpaper();
        assert!(!state.wallpaper);
        assert!(state.complete_install(b"install-appimage"));
    }

    #[test]
    fn metrics_rejects_superseded_starts_and_events_after_finish() {
        let mut state = Metrics::default();
        let old = state.prepare(true);
        let epoch = state.prepare(true);
        assert!(!state.started(old, 1, true));
        assert!(state.started(epoch, 2, true));
        let counts = Counts {
            bytes: 42,
            ..Counts::default()
        };
        assert!(!state.update(1, false, &u16s("running"), counts, &[]));
        assert!(state.update(2, false, &u16s("running"), counts, &[]));
        assert!(state.update(2, true, &u16s("partial"), counts, &u16s("unreadable")));
        assert!(!state.update(2, false, &u16s("running"), Counts::default(), &[]));
        assert!(!state.running);
        assert_eq!(state.counts.bytes, 42);
        assert_eq!(state.error, u16s("unreadable"));
    }

    #[test]
    fn trash_paths_match_virtual_aliases_and_exact_physical_root() {
        let files = u16s("/data/Trash/files");
        assert!(is_trash(&u16s("trash:///"), &files));
        assert!(is_trash(&u16s("/data/Trash/files///"), &files));
        assert!(!is_trash(&u16s("/data/Trash/files/child"), &files));
        assert!(!is_trash(&u16s("trash:////"), &files));
    }

    #[test]
    fn trash_completion_distinguishes_refresh_from_selection_changes() {
        assert_eq!(trash_completion(b"empty-trash"), 1);
        assert_eq!(trash_completion(b"restore-trash"), 2);
        assert_eq!(trash_completion(b"delete-permanently"), 2);
        assert_eq!(trash_completion(b"properties"), 0);
        assert!(completed_item(b"trashed"));
        assert!(completed_item(b"restored"));
        assert!(completed_item(b"deleted"));
        assert!(!completed_item(b"failed"));
    }

    #[test]
    fn trash_selection_preserves_completed_paths_and_empty_success_behavior() {
        let statuses: Vec<_> = ["trashed", "failed", "deleted", "restored", "trashed"]
            .iter()
            .map(|s| u16s(s))
            .collect();
        let paths: Vec<_> = ["/a", "/b", "", "/c", "/a"]
            .iter()
            .map(|s| u16s(s))
            .collect();
        let items: Vec<_> = statuses
            .iter()
            .zip(&paths)
            .map(|(status, path)| TrashItem {
                status: view(status),
                path: view(path),
            })
            .collect();
        let mut selected = [usize::MAX; 5];
        let mut clear = true;
        let count = unsafe {
            explorer_facade_trash_selection(
                items.as_ptr(),
                items.len(),
                true,
                selected.as_mut_ptr(),
                &mut clear,
            )
        };
        assert_eq!(&selected[..count], &[0, 3, 4]);
        assert!(!clear);
        let count = unsafe {
            explorer_facade_trash_selection(
                std::ptr::null(),
                0,
                true,
                std::ptr::null_mut(),
                &mut clear,
            )
        };
        assert_eq!(count, 0);
        assert!(clear);
        unsafe {
            explorer_facade_trash_selection(
                std::ptr::null(),
                0,
                false,
                std::ptr::null_mut(),
                &mut clear,
            )
        };
        assert!(!clear);
    }
}
