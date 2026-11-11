//! Owned snapshots keep callback-facing data alive across Qt reentrancy.
#![deny(unsafe_op_in_unsafe_fn)]
use crate::preview::{
    Batch, Entry, Item, Preview, Timers, Update, direct_image, preview_kind, visible_range,
};
use crate::{ExplorerCoreString, ExplorerCoreStringList};
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::{ptr, slice, str};

pub struct ExplorerPreview(Preview);
#[repr(C)]
pub struct ExplorerPreviewRange {
    first: usize,
    end: usize,
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_preview_visible_range(
    first: i32,
    last: i32,
    count: usize,
) -> ExplorerPreviewRange {
    let range = visible_range(first, last, count);
    ExplorerPreviewRange {
        first: range.start,
        end: range.end,
    }
}

/// # Safety
/// State is live and readable on the owning UI thread.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_preview_can_apply(
    state: *const ExplorerPreview,
    generation: u64,
    valid_url: bool,
) -> bool {
    // SAFETY: the caller keeps the state live and readable during the call.
    unsafe { &*state }.0.can_apply(generation, valid_url)
}

#[repr(C)]
pub struct ExplorerPreviewEntry {
    path: ExplorerCoreString,
    url: ExplorerCoreString,
    tier: ExplorerCoreString,
    modified: i64,
    size: i64,
    has_url: bool,
    remote: bool,
    directory: bool,
    broken: bool,
    limited: bool,
}
#[repr(C)]
pub struct ExplorerPreviewInput {
    generation: u64,
    request_id: u64,
    now: i64,
    first: i32,
    last: i32,
    target: i32,
    flag: bool,
    path: ExplorerCoreString,
    entries: *const ExplorerPreviewEntry,
    entry_count: usize,
    snapshot: *const ExplorerPreviewSnapshot,
    version: ExplorerCoreString,
    status: ExplorerCoreString,
    url: ExplorerCoreString,
    tier: ExplorerCoreString,
    local_valid: bool,
    retryable: bool,
    retry_after: i32,
}
#[repr(C)]
pub struct ExplorerPreviewView {
    dispatch_ms: i32,
    retry_ms: i32,
    generation: u64,
    ticket: u64,
    remote: bool,
    enabled: bool,
    pending: bool,
    has_batch: bool,
    has_update: bool,
    first: i32,
    last: i32,
    target: i32,
    selected_path: ExplorerCoreString,
    paths: ExplorerCoreStringList,
}
pub struct ExplorerPreviewSnapshot {
    timers: Timers,
    generation: u64,
    remote: bool,
    enabled: bool,
    pending: bool,
    visible: Option<(i32, i32, i32)>,
    selected_path: String,
    paths: Vec<String>,
    path_views: Vec<ExplorerCoreString>,
    batch: Option<Batch>,
    update: Option<Update>,
}
fn view(s: &str) -> ExplorerCoreString {
    ExplorerCoreString {
        data: s.as_ptr(),
        len: s.len(),
    }
}
unsafe fn input(s: &ExplorerCoreString) -> Result<String, i32> {
    if s.len > isize::MAX as usize || (s.data.is_null() && s.len != 0) {
        return Err(1);
    }
    let bytes = if s.len == 0 {
        &[]
    } else {
        // SAFETY: caller guarantees this readable byte range for the call.
        unsafe { slice::from_raw_parts(s.data, s.len) }
    };
    str::from_utf8(bytes).map(str::to_owned).map_err(|_| 1)
}
unsafe fn entries(p: &ExplorerPreviewInput) -> Result<Vec<Entry>, i32> {
    if p.entry_count > isize::MAX as usize / size_of::<ExplorerPreviewEntry>()
        || (p.entries.is_null() && p.entry_count != 0)
    {
        return Err(1);
    }
    let rows = if p.entry_count == 0 {
        &[]
    } else {
        // SAFETY: caller guarantees readable, aligned entries for the call.
        unsafe { slice::from_raw_parts(p.entries, p.entry_count) }
    };
    rows.iter()
        .map(|e| {
            // SAFETY: nested UTF-8 descriptors follow the same borrowed input contract.
            unsafe {
                Ok(Entry {
                    path: input(&e.path)?,
                    url: input(&e.url)?,
                    tier: input(&e.tier)?,
                    modified: e.modified,
                    size: e.size,
                    has_url: e.has_url,
                    remote: e.remote,
                    directory: e.directory,
                    broken: e.broken,
                    limited: e.limited,
                })
            }
        })
        .collect()
}
#[unsafe(no_mangle)]
pub extern "C" fn explorer_preview_new() -> *mut ExplorerPreview {
    catch_unwind(|| Box::into_raw(Box::new(ExplorerPreview(Preview::default()))))
        .unwrap_or(ptr::null_mut())
}
/// # Safety
/// Null or a live owned state from new, freed exactly once after all calls finish.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_preview_free(state: *mut ExplorerPreview) {
    if !state.is_null() {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            // SAFETY: ownership is transferred back exactly once.
            drop(unsafe { Box::from_raw(state) });
        }));
    }
}
/// # Safety
/// State must be live and exclusively accessible on the owning UI thread.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_preview_bind_request(
    state: *mut ExplorerPreview,
    request_id: u64,
    ticket: u64,
) -> i32 {
    catch_unwind(AssertUnwindSafe(|| {
        // SAFETY: a non-null state is live and exclusively accessible.
        let Some(state) = (unsafe { state.as_mut() }) else {
            return 1;
        };
        state.0.bind_request(request_id, ticket);
        0
    }))
    .unwrap_or(2)
}
/// # Safety
/// Live exclusive state, readable inputs/snapshots, separate writable output. See preview_core.h.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_preview_apply(
    state: *mut ExplorerPreview,
    operation: i32,
    p: *const ExplorerPreviewInput,
    out: *mut *mut ExplorerPreviewSnapshot,
) -> i32 {
    match catch_unwind(AssertUnwindSafe(|| -> Result<(), i32> {
        if state.is_null() || p.is_null() || out.is_null() || !(0..=11).contains(&operation) {
            return Err(1);
        }
        // SAFETY: pointers are live and input ranges remain readable through the call.
        let (p, rows, path, version, status, url, tier) = unsafe {
            let p = &*p;
            (
                p,
                entries(p)?,
                input(&p.path)?,
                input(&p.version)?,
                input(&p.status)?,
                input(&p.url)?,
                input(&p.tier)?,
            )
        };
        // Snapshots are independent allocations: borrow them without copying batch paths.
        let batch = if operation == 10 {
            if p.snapshot.is_null() {
                return Err(1);
            }
            // SAFETY: caller supplies a live TAKE snapshot.
            Some(unsafe { &*p.snapshot }.batch.as_ref().ok_or(1)?)
        } else {
            None
        };
        let update = if operation == 11 {
            if p.snapshot.is_null() {
                return Err(1);
            }
            // SAFETY: caller supplies a live ITEM snapshot.
            Some(unsafe { &*p.snapshot }.update.as_ref().ok_or(1)?)
        } else {
            None
        };
        // SAFETY: caller provides exclusive access, with no Rust borrows held by Qt.
        let state = unsafe { &mut (*state).0 };
        let mut result_batch = None;
        let mut result_update = None;
        let timers = match operation {
            0 | 1 => Timers::default(),
            2 => state.begin(p.generation, p.flag),
            3 => state.enable(p.flag),
            4 => state.visible(p.first, p.last, p.target, &rows, p.now),
            5 => state.select(&path, p.target, rows.iter().find(|e| e.path == path), p.now),
            6 => state.retry(
                &rows,
                rows.iter().find(|e| e.path == state.selected_path),
                p.now,
            ),
            7 => {
                result_batch = state.dispatch(&rows, p.now);
                Timers::default()
            }
            8 => {
                result_batch = state.take_request(p.request_id);
                Timers::default()
            }
            9 => state.resume(),
            10 => {
                if let Some(batch) = batch {
                    let (timers, update) = state.item(
                        batch,
                        Item {
                            path: &path,
                            version: &version,
                            status: &status,
                            url: &url,
                            tier: &tier,
                            local_valid: p.local_valid,
                            retryable: p.retryable,
                            retry_after: p.retry_after,
                        },
                        rows.iter().find(|e| e.path == path),
                        p.now,
                    );
                    result_update = update;
                    timers
                } else {
                    return Err(1);
                }
            }
            11 => {
                if let Some(update) = update {
                    state.acknowledge(
                        update,
                        rows.iter().find(|e| e.path == update.entry.path),
                        p.flag,
                        p.now,
                    )
                } else {
                    return Err(1);
                }
            }
            _ => return Err(1),
        };
        if operation == 8 && result_batch.is_none() {
            // SAFETY: output is writable and separate from the inputs.
            unsafe { *out = ptr::null_mut() };
            return Ok(());
        }
        let paths = if let Some(b) = &result_batch {
            b.intents.iter().map(|i| i.path.clone()).collect()
        } else if operation == 1 {
            state.queued_paths()
        } else {
            Vec::new()
        };
        let path_views = paths.iter().map(|s| view(s)).collect();
        let snapshot = Box::new(ExplorerPreviewSnapshot {
            timers,
            generation: state.generation,
            remote: state.remote,
            enabled: state.enabled,
            pending: state.pending(),
            visible: state.visible,
            selected_path: if operation == 1 {
                state.selected_path.clone()
            } else {
                String::new()
            },
            paths,
            path_views,
            batch: result_batch,
            update: result_update,
        });
        // SAFETY: output is writable and does not overlap state or input.
        unsafe { *out = Box::into_raw(snapshot) };
        Ok(())
    })) {
        Ok(Ok(())) => 0,
        Ok(Err(e)) => e,
        Err(_) => 2,
    }
}
/// # Safety
/// Snapshot is null or live for the entire use of its returned views.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_preview_view(
    snapshot: *const ExplorerPreviewSnapshot,
) -> ExplorerPreviewView {
    let empty = ExplorerPreviewView {
        dispatch_ms: -2,
        retry_ms: -2,
        generation: 0,
        ticket: 0,
        remote: false,
        enabled: true,
        pending: false,
        has_batch: false,
        has_update: false,
        first: 0,
        last: -1,
        target: 128,
        selected_path: view(""),
        paths: ExplorerCoreStringList {
            items: ptr::null(),
            len: 0,
        },
    };
    if snapshot.is_null() {
        return empty;
    }
    // SAFETY: caller retains the immutable snapshot through every use of these views.
    let s = unsafe { &*snapshot };
    let (first, last, target) = s.visible.unwrap_or((0, -1, 128));
    ExplorerPreviewView {
        dispatch_ms: s.timers.dispatch.unwrap_or(-2),
        retry_ms: s.timers.retry.unwrap_or(-2),
        generation: s.batch.as_ref().map_or(s.generation, |b| b.generation),
        ticket: s.batch.as_ref().map_or(0, |b| b.ticket),
        remote: s.remote,
        enabled: s.enabled,
        pending: s.pending,
        has_batch: s.batch.is_some(),
        has_update: s.update.is_some(),
        first,
        last,
        target: s.batch.as_ref().map_or(target, |b| b.target),
        selected_path: view(&s.selected_path),
        paths: ExplorerCoreStringList {
            items: s.path_views.as_ptr(),
            len: s.paths.len(),
        },
    }
}
/// # Safety
/// Null or a returned snapshot, freed exactly once after all view uses finish.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_preview_snapshot_free(snapshot: *mut ExplorerPreviewSnapshot) {
    if !snapshot.is_null() {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            // SAFETY: caller transfers ownership back exactly once.
            drop(unsafe { Box::from_raw(snapshot) });
        }));
    }
}

/// # Safety
/// Path is readable UTF-8 for the call; out is separate and writable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_preview_direct_image(
    path: ExplorerCoreString,
    out: *mut bool,
) -> i32 {
    match catch_unwind(AssertUnwindSafe(|| -> Result<(), i32> {
        if out.is_null() || path.len > isize::MAX as usize || (path.data.is_null() && path.len != 0)
        {
            return Err(1);
        }
        let bytes = if path.len == 0 {
            &[]
        } else {
            // SAFETY: caller supplies the readable byte range for this call.
            unsafe { slice::from_raw_parts(path.data, path.len) }
        };
        let path = str::from_utf8(bytes).map_err(|_| 1)?;
        // SAFETY: caller supplies a separate writable boolean output.
        unsafe { *out = direct_image(path) };
        Ok(())
    })) {
        Ok(Ok(())) => 0,
        Ok(Err(e)) => e,
        Err(_) => 2,
    }
}

/// # Safety
/// Path is readable UTF-8 for the call; it may be empty when a backend URL exists.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_preview_kind(
    remote: bool,
    directory: bool,
    broken: bool,
    has_backend_url: bool,
    path: ExplorerCoreString,
    out: *mut i32,
) -> i32 {
    match catch_unwind(AssertUnwindSafe(|| -> Result<(), i32> {
        if out.is_null() || path.len > isize::MAX as usize || (path.data.is_null() && path.len != 0)
        {
            return Err(1);
        }
        let bytes = if path.len == 0 {
            &[]
        } else {
            // SAFETY: caller supplies the readable byte range for this call.
            unsafe { slice::from_raw_parts(path.data, path.len) }
        };
        let path = str::from_utf8(bytes).map_err(|_| 1)?;
        // SAFETY: caller supplies a separate writable integer output.
        unsafe { *out = preview_kind(remote, directory, broken, has_backend_url, path) };
        Ok(())
    })) {
        Ok(Ok(())) => 0,
        Ok(Err(e)) => e,
        Err(_) => 2,
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    fn parameters() -> ExplorerPreviewInput {
        ExplorerPreviewInput {
            generation: 0,
            request_id: 0,
            now: 0,
            first: 0,
            last: -1,
            target: 128,
            flag: false,
            path: view(""),
            entries: ptr::null(),
            entry_count: 0,
            snapshot: ptr::null(),
            version: view(""),
            status: view(""),
            url: view(""),
            tier: view(""),
            local_valid: false,
            retryable: false,
            retry_after: 0,
        }
    }
    unsafe fn apply(
        state: *mut ExplorerPreview,
        op: i32,
        p: &ExplorerPreviewInput,
    ) -> *mut ExplorerPreviewSnapshot {
        let mut snapshot = ptr::null_mut();
        // SAFETY: tests use live state, valid descriptors and separate writable output.
        assert_eq!(
            unsafe { explorer_preview_apply(state, op, p, &mut snapshot) },
            0
        );
        snapshot
    }
    #[test]
    fn stateless_extension_check_rejects_invalid_utf8_and_preserves_output_on_error() {
        // SAFETY: valid input bytes/output remain live; intentional null/invalid UTF-8 are rejected.
        unsafe {
            let mut out = false;
            assert_eq!(
                explorer_preview_direct_image(view("/写真.AVIF"), &mut out),
                0
            );
            assert!(out);
            let bad = [255];
            assert_eq!(
                explorer_preview_direct_image(
                    ExplorerCoreString {
                        data: bad.as_ptr(),
                        len: 1
                    },
                    &mut out
                ),
                1
            );
            assert!(out);
            assert_eq!(
                explorer_preview_direct_image(view("a.png"), ptr::null_mut()),
                1
            );
            assert_eq!(explorer_preview_direct_image(view("a.mp4"), &mut out), 0);
            assert!(!out);
        }
    }
    #[test]
    fn malformed_descriptors_and_unknown_operations_leave_state_unchanged() {
        // SAFETY: intentional malformed descriptors/nulls are rejected before dereference;
        // all non-null allocations and UTF-8 buffers remain live through the calls.
        unsafe {
            let state = explorer_preview_new();
            let mut p = parameters();
            p.generation = 19;
            explorer_preview_snapshot_free(apply(state, 2, &p));
            let mut out = ptr::null_mut();
            let bad = [255];
            p.path = ExplorerCoreString {
                data: bad.as_ptr(),
                len: 1,
            };
            assert_eq!(explorer_preview_apply(state, 2, &p, &mut out), 1);
            p = parameters();
            p.entry_count = 1;
            assert_eq!(explorer_preview_apply(state, 4, &p, &mut out), 1);
            p = parameters();
            assert_eq!(explorer_preview_apply(state, 99, &p, &mut out), 1);
            assert_eq!(explorer_preview_apply(state, 2, &p, ptr::null_mut()), 1);
            assert_eq!(explorer_preview_apply(state, 10, &p, &mut out), 1);
            assert_eq!(explorer_preview_apply(ptr::null_mut(), 0, &p, &mut out), 1);
            let snapshot = apply(state, 0, &p);
            assert_eq!(explorer_preview_view(snapshot).generation, 19);
            assert!(out.is_null());
            explorer_preview_snapshot_free(snapshot);
            explorer_preview_free(state);
        }
    }
    #[test]
    fn snapshots_retain_utf8_paths_after_state_destruction() {
        // SAFETY: live handles are freed once; borrowed input/owned snapshot views stay live for use.
        unsafe {
            let state = explorer_preview_new();
            let mut p = parameters();
            p.path = view("/\u{feff}写真.mp4");
            let entry = ExplorerPreviewEntry {
                path: view("/\u{feff}写真.mp4"),
                url: view(""),
                tier: view(""),
                modified: 0,
                size: 0,
                has_url: false,
                remote: false,
                directory: false,
                broken: false,
                limited: false,
            };
            p.entries = &entry;
            p.entry_count = 1;
            explorer_preview_snapshot_free(apply(state, 5, &p));
            let context = apply(state, 1, &parameters());
            let dispatch = apply(state, 7, &parameters());
            let view = explorer_preview_view(dispatch);
            assert!(view.has_batch);
            assert_eq!(view.paths.len, 1);
            let mut p = parameters();
            assert_eq!(explorer_preview_bind_request(state, 40, view.ticket), 0);
            p.request_id = 39;
            let unrelated = apply(state, 8, &p);
            assert!(!explorer_preview_view(unrelated).has_batch);
            explorer_preview_snapshot_free(unrelated);

            p.request_id = 40;
            let batch = apply(state, 8, &p);
            assert!(explorer_preview_view(batch).has_batch);
            let duplicate = apply(state, 8, &p);
            assert!(!explorer_preview_view(duplicate).has_batch);
            explorer_preview_snapshot_free(duplicate);
            explorer_preview_free(state);
            assert_eq!(
                input(&explorer_preview_view(context).selected_path).unwrap(),
                "/\u{feff}写真.mp4"
            );
            assert_eq!(
                input(&*explorer_preview_view(batch).paths.items).unwrap(),
                "/\u{feff}写真.mp4"
            );
            explorer_preview_snapshot_free(batch);
            explorer_preview_snapshot_free(dispatch);
            explorer_preview_snapshot_free(context);
        }
    }
}
