//! Qt-thread interface; owned snapshots survive cancellation and reentrant calls.
#![deny(unsafe_op_in_unsafe_fn)]
use crate::directory_index_ffi::ExplorerDirectoryKey;
use crate::navigation_requests::{ContentRequest, Kind, MetadataBatch, Requests};
use std::ptr;

#[repr(C)]
pub struct ExplorerNavContentView {
    id: u64,
    generation: u64,
    path: ExplorerDirectoryKey,
    kind: u8,
}

fn view(path: &[u16]) -> ExplorerDirectoryKey {
    ExplorerDirectoryKey {
        data: path.as_ptr(),
        len: path.len(),
    }
}

fn kind(value: u8) -> Option<Kind> {
    match value {
        1 => Some(Kind::List),
        2 => Some(Kind::Search),
        3 => Some(Kind::Recent),
        _ => None,
    }
}

fn owned<T>(value: Option<T>) -> *mut T {
    value.map_or(ptr::null_mut(), |value| Box::into_raw(Box::new(value)))
}

macro_rules! free {
    ($name:ident, $type:ty) => {
        /// # Safety
        /// Pointer must be null or a live allocation returned by this interface, consumed once.
        #[unsafe(no_mangle)]
        pub unsafe extern "C" fn $name(value: *mut $type) {
            if !value.is_null() {
                drop(unsafe { Box::from_raw(value) });
            }
        }
    };
}

free!(explorer_nav_requests_free, Requests);
free!(explorer_nav_content_free, ContentRequest);
free!(explorer_nav_metadata_free, MetadataBatch);

#[unsafe(no_mangle)]
pub extern "C" fn explorer_nav_requests_new() -> *mut Requests {
    Box::into_raw(Box::new(Requests::default()))
}

/// # Safety
/// State must be live and readable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_requests_generation(state: *const Requests) -> u64 {
    unsafe { &*state }.generation
}

/// # Safety
/// State must be live and exclusively accessible.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_requests_begin(state: *mut Requests) -> u64 {
    unsafe { &mut *state }.begin()
}

/// # Safety
/// State must be live and exclusive; path must be readable and not alias state.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_requests_bind(
    state: *mut Requests,
    id: u64,
    generation: u64,
    request_kind: u8,
    path: ExplorerDirectoryKey,
) -> bool {
    let (Some(kind), Ok(path)) = (kind(request_kind), unsafe { path.units() }) else {
        return false;
    };
    unsafe { &mut *state }.bind(id, generation, kind, path)
}

/// # Safety
/// State must be live and exclusively accessible.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_requests_cancel(state: *mut Requests) -> *mut ContentRequest {
    owned(unsafe { &mut *state }.cancel())
}

/// # Safety
/// State must be live and exclusive; path must be readable and not alias state.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_requests_complete(
    state: *mut Requests,
    id: u64,
    request_kind: u8,
    path: ExplorerDirectoryKey,
    searching: bool,
) -> *mut ContentRequest {
    let expected = kind(request_kind);
    if request_kind != 0 && expected.is_none() {
        return ptr::null_mut();
    }
    let Ok(path) = (unsafe { path.units() }) else {
        return ptr::null_mut();
    };
    owned(unsafe { &mut *state }.complete(id, expected, path, searching))
}

/// # Safety
/// Request must be live; the view borrows its path.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_content_view(
    content: *const ContentRequest,
) -> ExplorerNavContentView {
    let content = unsafe { &*content };
    ExplorerNavContentView {
        id: content.id,
        generation: content.generation,
        kind: content.kind as u8,
        path: view(&content.path),
    }
}

/// # Safety
/// State must be live and exclusively accessible.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_metadata_clear_queue(state: *mut Requests) {
    unsafe { &mut *state }.clear_queue();
}

#[repr(C)]
pub struct MetadataRange {
    first: i32,
    end: i32,
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_nav_metadata_range(
    has_path: bool,
    remote: bool,
    rows: i32,
    first: i32,
    last: i32,
) -> MetadataRange {
    if !has_path || remote || rows <= 0 {
        return MetadataRange { first: 0, end: 0 };
    }
    let first = first.max(0).min(rows);
    let end = last.saturating_add(1).clamp(first, rows);
    MetadataRange { first, end }
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_nav_metadata_eligible(
    remote: bool,
    limited: bool,
    local_file: bool,
    ready: bool,
) -> bool {
    !remote && !limited && local_file && !ready
}

/// # Safety
/// State must be live and exclusive; path must be readable and not alias state.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_metadata_offer(
    state: *mut Requests,
    path: ExplorerDirectoryKey,
    bytes: usize,
) {
    if let Ok(path) = unsafe { path.units() } {
        unsafe { &mut *state }.offer(path, bytes);
    }
}

/// # Safety
/// State must be live and readable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_metadata_delay(
    state: *const Requests,
    initial_ready: bool,
) -> i32 {
    let state = unsafe { &*state };
    if !state.has_queue() {
        -1
    } else if !state.can_dispatch() {
        -2
    } else if initial_ready {
        50
    } else {
        0
    }
}

/// # Safety
/// State must be live and readable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_metadata_resume(
    state: *const Requests,
    completed_generation: u64,
) -> bool {
    let state = unsafe { &*state };
    completed_generation != 0 && completed_generation == state.generation && state.can_dispatch()
}

/// # Safety
/// State must be live and exclusively accessible.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_metadata_reserve(
    state: *mut Requests,
    remote: bool,
) -> *mut MetadataBatch {
    owned(unsafe { &mut *state }.reserve(remote))
}

/// # Safety
/// Batch must be live and readable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_metadata_token(batch: *const MetadataBatch) -> u64 {
    unsafe { &*batch }.token
}

/// # Safety
/// Batch must be live and readable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_metadata_count(batch: *const MetadataBatch) -> usize {
    unsafe { &*batch }.paths.len()
}

/// # Safety
/// Batch must be live; the view borrows its path.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_metadata_path(
    batch: *const MetadataBatch,
    index: usize,
) -> ExplorerDirectoryKey {
    unsafe { &*batch }
        .paths
        .get(index)
        .map_or(view(&[]), |path| view(path))
}

/// # Safety
/// State must be live and exclusively accessible.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_metadata_bind(
    state: *mut Requests,
    token: u64,
    id: u64,
) -> bool {
    unsafe { &mut *state }.bind_metadata(token, id)
}

#[repr(C)]
pub struct MetadataCompletion {
    generation: u64,
    apply: bool,
}

/// # Safety
/// State must be live and exclusive. Operation must be readable and separate from state.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_metadata_complete(
    state: *mut Requests,
    id: u64,
    ok: bool,
    operation: ExplorerDirectoryKey,
) -> MetadataCompletion {
    let state = unsafe { &mut *state };
    let generation = state.finish_metadata(id).unwrap_or_default();
    let apply = ok
        && generation != 0
        && generation == state.generation
        && unsafe { operation.units() }.is_ok_and(|name| {
            name.iter()
                .copied()
                .eq("file-visual-metadata".encode_utf16())
        });
    MetadataCompletion { generation, apply }
}

/// # Safety
/// State must be live and exclusively accessible.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_metadata_cancel(state: *mut Requests) -> u64 {
    unsafe { &mut *state }.cancel_metadata()
}
