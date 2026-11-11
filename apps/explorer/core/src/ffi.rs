//! Synchronous C boundary; ownership and buffer lifetimes are specified in explorer_core.h.

#![deny(unsafe_op_in_unsafe_fn)]

use super::selection::{Item, Selection};
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::{slice, str};

/// Opaque state allocation owned by the C++ adapter.
pub struct ExplorerCoreState(Selection);

/// A borrowed UTF-8 string. Its bytes remain valid until the next state mutation.
#[repr(C)]
pub struct ExplorerCoreString {
    pub data: *const u8,
    pub len: usize,
}

#[repr(C)]
pub struct ExplorerCoreUtf16String {
    pub data: *const u16,
    pub len: usize,
}

/// A row supplied when the Qt model changes.
#[repr(C)]
pub struct ExplorerCoreRow {
    pub name: ExplorerCoreString,
    pub path: ExplorerCoreString,
}

const OK: i32 = 0;
const INVALID: i32 = 1;
const PANIC: i32 = 2;

unsafe fn read_string(value: &ExplorerCoreString) -> Result<&str, ()> {
    if value.len > isize::MAX as usize || (value.data.is_null() && value.len != 0) {
        return Err(());
    }
    // SAFETY: The C caller promises each non-null pointer addresses `len` readable bytes.
    let bytes = if value.len == 0 {
        &[]
    } else {
        unsafe { slice::from_raw_parts(value.data, value.len) }
    };
    str::from_utf8(bytes).map_err(|_| ())
}

unsafe fn read_utf16(value: &ExplorerCoreUtf16String) -> Result<&[u16], ()> {
    if value.len > isize::MAX as usize / std::mem::size_of::<u16>()
        || (value.data.is_null() && value.len != 0)
    {
        return Err(());
    }
    if value.len == 0 {
        Ok(&[])
    } else {
        // SAFETY: The C caller promises each non-null pointer addresses `len` readable units.
        Ok(unsafe { slice::from_raw_parts(value.data, value.len) })
    }
}

fn with_state(state: *mut ExplorerCoreState, operation: impl FnOnce(&mut Selection)) -> i32 {
    if state.is_null() {
        return INVALID;
    }
    match catch_unwind(AssertUnwindSafe(|| {
        // SAFETY: the adapter owns this live opaque allocation and serializes calls.
        operation(unsafe { &mut (*state).0 });
    })) {
        Ok(()) => OK,
        Err(_) => PANIC,
    }
}

fn with_state_ref<T>(
    state: *const ExplorerCoreState,
    operation: impl FnOnce(&Selection) -> T,
) -> Option<T> {
    if state.is_null() {
        return None;
    }
    catch_unwind(AssertUnwindSafe(|| {
        // SAFETY: the adapter owns this live opaque allocation and serializes calls.
        operation(unsafe { &(*state).0 })
    }))
    .ok()
}

fn ffi_status(operation: impl FnOnce() -> i32) -> i32 {
    catch_unwind(AssertUnwindSafe(operation)).unwrap_or(PANIC)
}

unsafe fn with_input(
    state: *mut ExplorerCoreState,
    input: ExplorerCoreString,
    operation: impl FnOnce(&mut Selection, &str),
) -> i32 {
    ffi_status(|| {
        if state.is_null() {
            return INVALID;
        }
        // SAFETY: the export's caller supplies the readable byte range.
        let Ok(value) = (unsafe { read_string(&input) }) else {
            return INVALID;
        };
        // Inputs may be views returned by our getters. Copy before borrowing the
        // state mutably: the operation can invalidate the original string.
        let owned = value.to_owned();
        with_state(state, |selection| operation(selection, &owned))
    })
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_core_state_new() -> *mut ExplorerCoreState {
    catch_unwind(|| Box::into_raw(Box::new(ExplorerCoreState(Selection::default()))))
        .unwrap_or(std::ptr::null_mut())
}

#[unsafe(no_mangle)]
/// # Safety
/// `state` must be null or a live state allocation. A non-null state must be freed only once.
pub unsafe extern "C" fn explorer_core_state_free(state: *mut ExplorerCoreState) {
    if !state.is_null() {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            // SAFETY: ownership is transferred exactly once by the C++ RAII wrapper.
            drop(unsafe { Box::from_raw(state) });
        }));
    }
}

/// Compare and commit the last snapshot sent to the Qt adapter. Bits 0..3 represent
/// selected file, selected files, selected paths, and anchor index respectively.
#[unsafe(no_mangle)]
/// # Safety
/// State and all non-empty input ranges must be live/readable for this call.
pub unsafe extern "C" fn explorer_core_publish_snapshot(
    state: *mut ExplorerCoreState,
    file: ExplorerCoreUtf16String,
    files: *const ExplorerCoreUtf16String,
    file_count: usize,
    paths: *const ExplorerCoreUtf16String,
    path_count: usize,
    index: isize,
    changes: *mut u32,
) -> i32 {
    ffi_status(|| {
        if state.is_null()
            || changes.is_null()
            || file_count > isize::MAX as usize / std::mem::size_of::<ExplorerCoreUtf16String>()
            || path_count > isize::MAX as usize / std::mem::size_of::<ExplorerCoreUtf16String>()
            || (files.is_null() && file_count != 0)
            || (paths.is_null() && path_count != 0)
        {
            return INVALID;
        }
        // SAFETY: caller supplies the descriptor arrays for the duration of this call.
        let file_inputs = if file_count == 0 {
            &[]
        } else {
            unsafe { slice::from_raw_parts(files, file_count) }
        };
        let path_inputs = if path_count == 0 {
            &[]
        } else {
            unsafe { slice::from_raw_parts(paths, path_count) }
        };
        // Copy all borrowed views before mutably borrowing state.
        let Ok(file) = (unsafe { read_utf16(&file) }) else {
            return INVALID;
        };
        let mut owned_files = Vec::with_capacity(file_count);
        for value in file_inputs {
            let Ok(value) = (unsafe { read_utf16(value) }) else {
                return INVALID;
            };
            owned_files.push(value.to_vec());
        }
        let mut owned_paths = Vec::with_capacity(path_count);
        for value in path_inputs {
            let Ok(value) = (unsafe { read_utf16(value) }) else {
                return INVALID;
            };
            owned_paths.push(value.to_vec());
        }
        match catch_unwind(AssertUnwindSafe(|| {
            // SAFETY: state is live and exclusively accessed by the serialized adapter.
            let value = unsafe {
                (*state)
                    .0
                    .publish_snapshot(file, &owned_files, &owned_paths, index)
            };
            // SAFETY: caller supplies a writable result pointer.
            unsafe {
                *changes = value;
            }
        })) {
            Ok(()) => OK,
            Err(_) => PANIC,
        }
    })
}

#[unsafe(no_mangle)]
/// # Safety
/// State must be live; `rows` and every non-empty string range must be readable for the call.
pub unsafe extern "C" fn explorer_core_set_rows(
    state: *mut ExplorerCoreState,
    rows: *const ExplorerCoreRow,
    count: usize,
) -> i32 {
    ffi_status(|| {
        if state.is_null()
            || count > isize::MAX as usize / std::mem::size_of::<ExplorerCoreRow>()
            || (rows.is_null() && count != 0)
        {
            return INVALID;
        }
        // SAFETY: caller provides `count` contiguous readable row descriptors.
        let input = if count == 0 {
            &[]
        } else {
            unsafe { slice::from_raw_parts(rows, count) }
        };
        let mut owned = Vec::with_capacity(count);
        for row in input {
            // SAFETY: caller provides each string's readable byte range.
            let (Ok(name), Ok(path)) = (unsafe { read_string(&row.name) }, unsafe {
                read_string(&row.path)
            }) else {
                return INVALID;
            };
            owned.push(Item {
                name: name.to_owned(),
                path: path.to_owned(),
            });
        }
        with_state(state, |selection| selection.set_rows(owned))
    })
}

/// # Safety
/// `state` must be null or point to a live state allocation owned by the caller.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_core_clear(state: *mut ExplorerCoreState) -> i32 {
    with_state(state, Selection::clear)
}
/// # Safety
/// `state` must be null or point to a live state allocation owned by the caller.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_core_select_all(state: *mut ExplorerCoreState) -> i32 {
    with_state(state, Selection::select_all)
}

#[unsafe(no_mangle)]
/// # Safety
/// State must be live or null, and `name` must point to a readable UTF-8 range of `len` bytes.
pub unsafe extern "C" fn explorer_core_select_name(
    state: *mut ExplorerCoreState,
    name: ExplorerCoreString,
) -> i32 {
    // SAFETY: caller provides the live state and input range.
    unsafe { with_input(state, name, Selection::select_by_name) }
}

#[unsafe(no_mangle)]
/// # Safety
/// State must be live or null, and `path` must point to a readable UTF-8 range of `len` bytes.
pub unsafe extern "C" fn explorer_core_select_path(
    state: *mut ExplorerCoreState,
    path: ExplorerCoreString,
) -> i32 {
    // SAFETY: caller provides the live state and input range.
    unsafe { with_input(state, path, Selection::select_by_path) }
}

#[unsafe(no_mangle)]
/// # Safety
/// State must be live; `paths` and each non-empty string range must be readable for the call.
pub unsafe extern "C" fn explorer_core_remove_paths(
    state: *mut ExplorerCoreState,
    paths: *const ExplorerCoreString,
    count: usize,
) -> i32 {
    ffi_status(|| {
        if state.is_null()
            || count > isize::MAX as usize / std::mem::size_of::<ExplorerCoreString>()
            || (paths.is_null() && count != 0)
        {
            return INVALID;
        }
        // SAFETY: caller provides `count` contiguous readable string descriptors.
        let input = if count == 0 {
            &[]
        } else {
            unsafe { slice::from_raw_parts(paths, count) }
        };
        let mut owned = Vec::with_capacity(count);
        for path in input {
            // SAFETY: caller provides each string's readable byte range.
            let Ok(path) = (unsafe { read_string(path) }) else {
                return INVALID;
            };
            owned.push(path.to_owned());
        }
        with_state(state, |s| s.remove_paths(&owned))
    })
}

#[unsafe(no_mangle)]
/// # Safety
/// State must be live or null, and `name` must point to a readable UTF-8 range of `len` bytes.
pub unsafe extern "C" fn explorer_core_select(
    state: *mut ExplorerCoreState,
    name: ExplorerCoreString,
    index: isize,
    ctrl: bool,
    shift: bool,
    preserve: bool,
) -> i32 {
    // SAFETY: caller provides the live state and input range.
    unsafe {
        with_input(state, name, |s, name| {
            s.select(name, index, ctrl, shift, preserve)
        })
    }
}

#[unsafe(no_mangle)]
/// # Safety
/// State must be live or null, and `name` must point to a readable UTF-8 range of `len` bytes.
pub unsafe extern "C" fn explorer_core_prepare_drag(
    state: *mut ExplorerCoreState,
    name: ExplorerCoreString,
    index: isize,
) -> i32 {
    // SAFETY: caller provides the live state and input range.
    unsafe { with_input(state, name, |s, name| s.prepare_drag(name, index)) }
}

/// # Safety
/// `state` must be null or point to a live state allocation owned by the caller.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_core_reconcile(state: *mut ExplorerCoreState) -> i32 {
    with_state(state, Selection::reconcile)
}

/// # Safety
/// State must be live or null, and `path` must point to a readable UTF-8 range of `len` bytes.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_core_select_when_available(
    state: *mut ExplorerCoreState,
    path: ExplorerCoreString,
) -> i32 {
    unsafe { with_input(state, path, Selection::select_when_available) }
}

/// # Safety
/// State must be live or null. The returned view borrows it until mutation.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_core_pending_path(
    state: *const ExplorerCoreState,
) -> ExplorerCoreString {
    with_state_ref(state, |s| ExplorerCoreString {
        data: s.pending_path.as_ptr(),
        len: s.pending_path.len(),
    })
    .unwrap_or(ExplorerCoreString {
        data: std::ptr::null(),
        len: 0,
    })
}

/// # Safety
/// State and input must be live; the resource callback must not retain inputs or unwind.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_core_discard_pending_outside(
    state: *mut ExplorerCoreState,
    folder: ExplorerCoreString,
    resource_compare: Option<
        unsafe extern "C" fn(*mut std::ffi::c_void, ExplorerCoreString, ExplorerCoreString) -> bool,
    >,
    context: *mut std::ffi::c_void,
) -> i32 {
    let Ok(folder) = (unsafe { read_string(&folder) }) else {
        return INVALID;
    };
    with_state(state, |s| {
        if s.pending_path.is_empty() {
            return;
        }
        let pending = &s.pending_path;
        let same = if pending.starts_with(':') || folder.starts_with(':') {
            resource_compare.is_some_and(|compare| unsafe {
                compare(
                    context,
                    ExplorerCoreString {
                        data: pending.as_ptr(),
                        len: pending.len(),
                    },
                    ExplorerCoreString {
                        data: folder.as_ptr(),
                        len: folder.len(),
                    },
                )
            })
        } else {
            let cwd = std::env::current_dir()
                .unwrap_or_default()
                .to_string_lossy()
                .into_owned();
            crate::runtime_paths::absolute_parent(pending, &cwd)
                == crate::runtime_paths::absolute_directory(folder, &cwd)
        };
        if !same {
            s.pending_path.clear();
        }
    })
}

#[unsafe(no_mangle)]
/// # Safety
/// State must be live or null, and `name` must point to a readable UTF-8 range of `len` bytes.
pub unsafe extern "C" fn explorer_core_is_name_selected(
    state: *const ExplorerCoreState,
    name: ExplorerCoreString,
) -> bool {
    // SAFETY: caller provides `name`'s readable byte range.
    let Ok(name) = (unsafe { read_string(&name) }) else {
        return false;
    };
    with_state_ref(state, |s| s.is_selected_name(name)).unwrap_or(false)
}

#[unsafe(no_mangle)]
/// # Safety
/// State must be live or null, and `path` must point to a readable UTF-8 range of `len` bytes.
pub unsafe extern "C" fn explorer_core_is_path_selected(
    state: *const ExplorerCoreState,
    path: ExplorerCoreString,
) -> bool {
    // SAFETY: caller provides `path`'s readable byte range.
    let Ok(path) = (unsafe { read_string(&path) }) else {
        return false;
    };
    with_state_ref(state, |s| s.is_selected_path(path)).unwrap_or(false)
}

/// # Safety
/// `state` must be null or point to a live state allocation owned by the caller.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_core_selected_count(state: *const ExplorerCoreState) -> usize {
    with_state_ref(state, |s| s.selected.len()).unwrap_or(0)
}

#[unsafe(no_mangle)]
/// # Safety
/// State must be live or null; the returned view is borrowed until the next mutation or free.
pub unsafe extern "C" fn explorer_core_selected_path(
    state: *const ExplorerCoreState,
    index: usize,
) -> ExplorerCoreString {
    if state.is_null() {
        return ExplorerCoreString {
            data: std::ptr::null(),
            len: 0,
        };
    }
    // SAFETY: caller guarantees state remains alive until the borrowed result is copied.
    let Some(item) = (unsafe { &(*state).0.selected }).get(index) else {
        return ExplorerCoreString {
            data: std::ptr::null(),
            len: 0,
        };
    };
    ExplorerCoreString {
        data: item.path.as_ptr(),
        len: item.path.len(),
    }
}

#[unsafe(no_mangle)]
/// # Safety
/// State must be live or null; the returned view is borrowed until the next mutation or free.
pub unsafe extern "C" fn explorer_core_selected_name(
    state: *const ExplorerCoreState,
    index: usize,
) -> ExplorerCoreString {
    if state.is_null() {
        return ExplorerCoreString {
            data: std::ptr::null(),
            len: 0,
        };
    }
    // SAFETY: caller guarantees state remains alive until the borrowed result is copied.
    let Some(value) = (unsafe { &(*state).0.selected_files }).get(index) else {
        return ExplorerCoreString {
            data: std::ptr::null(),
            len: 0,
        };
    };
    ExplorerCoreString {
        data: value.as_ptr(),
        len: value.len(),
    }
}

/// # Safety
/// `state` must be null or point to a live state allocation owned by the caller.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_core_selected_files_count(
    state: *const ExplorerCoreState,
) -> usize {
    with_state_ref(state, |s| s.selected_files.len()).unwrap_or(0)
}

#[unsafe(no_mangle)]
/// # Safety
/// State must be live or null; the returned view is borrowed until the next mutation or free.
pub unsafe extern "C" fn explorer_core_selected_file(
    state: *const ExplorerCoreState,
) -> ExplorerCoreString {
    if state.is_null() {
        return ExplorerCoreString {
            data: std::ptr::null(),
            len: 0,
        };
    }
    // SAFETY: caller guarantees state remains alive until the borrowed result is copied.
    let value = unsafe { &(*state).0 }.selected_file();
    ExplorerCoreString {
        data: value.as_ptr(),
        len: value.len(),
    }
}

/// # Safety
/// `state` must be null or point to a live state allocation owned by the caller.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_core_last_selected_index(
    state: *const ExplorerCoreState,
) -> isize {
    with_state_ref(state, |s| s.anchor_index).unwrap_or(-1)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn string(value: &str) -> ExplorerCoreString {
        ExplorerCoreString {
            data: value.as_ptr(),
            len: value.len(),
        }
    }

    #[test]
    fn mutators_accept_borrowed_getter_views_as_inputs() {
        let state = explorer_core_state_new();
        assert!(!state.is_null());
        let rows = [
            ExplorerCoreRow {
                name: string("ação.txt"),
                path: string("/ação.txt"),
            },
            ExplorerCoreRow {
                name: string("二.txt"),
                path: string("/二.txt"),
            },
        ];
        // SAFETY: buffers and descriptors outlive their calls, and state is owned here.
        unsafe {
            assert_eq!(explorer_core_set_rows(state, rows.as_ptr(), rows.len()), OK);
            assert_eq!(explorer_core_select_path(state, string("/ação.txt")), OK);
            let primary_name = explorer_core_selected_name(state, 0);
            // Shift replaces the strings backing primary_name during the call.
            assert_eq!(
                explorer_core_select(state, primary_name, 1, false, true, false),
                OK
            );
            assert_eq!(
                read_string(&explorer_core_selected_file(state)),
                Ok("ação.txt")
            );
            assert_eq!(explorer_core_selected_count(state), 2);
            assert_eq!(
                read_string(&explorer_core_selected_name(state, 1)),
                Ok("二.txt")
            );
            explorer_core_state_free(state);
        }
    }

    #[test]
    fn invalid_inputs_leave_the_previous_selection_intact() {
        let state = explorer_core_state_new();
        assert!(!state.is_null());
        let valid = ExplorerCoreRow {
            name: string("one"),
            path: string("/one"),
        };
        let invalid_bytes = [0xff];
        let invalid = ExplorerCoreRow {
            name: ExplorerCoreString {
                data: invalid_bytes.as_ptr(),
                len: 1,
            },
            path: string("/invalid"),
        };
        // SAFETY: valid readable ranges, plus oversized ranges explicitly rejected before dereference.
        unsafe {
            assert_eq!(explorer_core_set_rows(state, &valid, 1), OK);
            assert_eq!(explorer_core_select_path(state, string("/one")), OK);
            assert_eq!(explorer_core_set_rows(state, &invalid, 1), INVALID);
            assert_eq!(explorer_core_set_rows(state, &valid, usize::MAX), INVALID);
            assert_eq!(
                explorer_core_select_name(
                    state,
                    ExplorerCoreString {
                        data: invalid_bytes.as_ptr(),
                        len: 1,
                    }
                ),
                INVALID
            );
            assert_eq!(
                explorer_core_select_path(
                    state,
                    ExplorerCoreString {
                        data: valid.path.data,
                        len: usize::MAX,
                    }
                ),
                INVALID
            );
            assert_eq!(
                read_string(&explorer_core_selected_path(state, 0)),
                Ok("/one")
            );
            assert_eq!(read_string(&explorer_core_selected_file(state)), Ok("one"));
            explorer_core_state_free(state);
        }
    }

    #[test]
    fn ffi_rejects_null_and_malformed_inputs_and_accepts_empty_rows() {
        let state = explorer_core_state_new();
        assert!(!state.is_null());
        // SAFETY: `state` is freshly allocated and is freed exactly once below.
        unsafe {
            assert_eq!(explorer_core_set_rows(state, std::ptr::null(), 1), INVALID);
            assert_eq!(explorer_core_set_rows(state, std::ptr::null(), 0), OK);
            assert_eq!(
                explorer_core_select_name(
                    state,
                    ExplorerCoreString {
                        data: std::ptr::null(),
                        len: 1
                    }
                ),
                INVALID
            );
            assert_eq!(
                explorer_core_select_name(
                    state,
                    ExplorerCoreString {
                        data: std::ptr::null(),
                        len: 0
                    }
                ),
                OK
            );
            explorer_core_state_free(state);
        }
    }

    #[test]
    fn ffi_copies_inputs_and_returns_borrowed_utf8_until_mutation() {
        let state = explorer_core_state_new();
        assert!(!state.is_null());
        let row_name = "München.txt".as_bytes().to_vec();
        let row_path = "/fixture/München.txt".as_bytes().to_vec();
        let row = ExplorerCoreRow {
            name: ExplorerCoreString {
                data: row_name.as_ptr(),
                len: row_name.len(),
            },
            path: ExplorerCoreString {
                data: row_path.as_ptr(),
                len: row_path.len(),
            },
        };
        // SAFETY: row byte buffers stay alive through the call; state is live and freed once.
        unsafe {
            assert_eq!(explorer_core_set_rows(state, &row, 1), OK);
        }
        drop(row_name);
        drop(row_path);
        let selected_path = "/fixture/München.txt".as_bytes().to_vec();
        // SAFETY: selected_path is live through the call and state remains live.
        unsafe {
            assert_eq!(
                explorer_core_select_path(
                    state,
                    ExplorerCoreString {
                        data: selected_path.as_ptr(),
                        len: selected_path.len()
                    }
                ),
                OK
            );
            let view = explorer_core_selected_file(state);
            assert_eq!(
                std::str::from_utf8(slice::from_raw_parts(view.data, view.len)),
                Ok("München.txt")
            );
            assert_eq!(explorer_core_clear(state), OK);
            assert_eq!(explorer_core_selected_files_count(state), 0);
            explorer_core_state_free(state);
        }
    }
}
