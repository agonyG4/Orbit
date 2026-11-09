//! Directory metrics projection and trash routing policy for the Explorer facade.
use crate::directory_index_ffi::ExplorerDirectoryKey;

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
}
