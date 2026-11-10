//! Ownership-preserving C boundary for the thumbnail policy.

#![deny(unsafe_op_in_unsafe_fn)]

use crate::ffi::ExplorerCoreString;
use crate::thumbnail_policy::{Mode, ThumbnailPolicy};
use crate::thumbnail_policy_storage;
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::{ptr, slice, str};

const OK: i32 = 0;
const INVALID: i32 = 1;
const PANIC: i32 = 2;
const MAX_STATE_BYTES: usize = 1024 * 1024;

/// A policy allocation exclusively owned by its C++ adapter.
pub struct ExplorerThumbnailPolicy(ThumbnailPolicy);

/// An owned byte buffer. Release with `explorer_core_bytes_free` exactly once.
#[repr(C)]
pub struct ExplorerCoreBytes {
    pub data: *mut u8,
    pub len: usize,
}

/// A batch of string views owned by an opaque roots snapshot.
#[repr(C)]
pub struct ExplorerCoreStringList {
    pub items: *const ExplorerCoreString,
    pub len: usize,
}

/// Holds strings and their descriptors until explicitly freed by the caller.
pub struct ExplorerThumbnailRoots {
    _strings: Vec<String>,
    views: Vec<ExplorerCoreString>,
}

fn status(f: impl FnOnce() -> Result<(), i32>) -> i32 {
    match catch_unwind(AssertUnwindSafe(f)) {
        Ok(Ok(())) => OK,
        Ok(Err(error)) => error,
        Err(_) => PANIC,
    }
}

unsafe fn input(value: ExplorerCoreString) -> Result<String, i32> {
    if value.len > isize::MAX as usize || (value.data.is_null() && value.len != 0) {
        return Err(INVALID);
    }
    let bytes = if value.len == 0 {
        &[]
    } else {
        // SAFETY: the caller provides a readable range for the duration of this call.
        unsafe { slice::from_raw_parts(value.data, value.len) }
    };
    str::from_utf8(bytes)
        .map(str::to_owned)
        .map_err(|_| INVALID)
}

// QDate supports years across the i32 range. This bound contains all such
// Julian days and leaves ample room for arithmetic on the 28-day window.
fn policy_day(julian: i64) -> Option<i64> {
    (-1_000_000_000_000..=1_000_000_000_000)
        .contains(&julian)
        .then(|| julian - 1_721_120)
}

/// # Safety
/// All ranges must be readable, UTF-8 encoded, and `out` writable. See explorer_core.h.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_policy_new(
    defaults: *const ExplorerCoreString,
    count: usize,
    home: ExplorerCoreString,
    out: *mut *mut ExplorerThumbnailPolicy,
) -> i32 {
    status(|| {
        if out.is_null()
            || count > isize::MAX as usize / size_of::<ExplorerCoreString>()
            || (defaults.is_null() && count != 0)
        {
            return Err(INVALID);
        }
        // SAFETY: `out` is writable as required by the caller contract.
        unsafe { *out = ptr::null_mut() };
        let roots = if count == 0 {
            &[]
        } else {
            // SAFETY: the caller supplies `count` readable descriptors.
            unsafe { slice::from_raw_parts(defaults, count) }
        };
        let mut owned = Vec::with_capacity(roots.len());
        for root in roots {
            // SAFETY: each descriptor's byte range is readable for this call.
            owned.push(unsafe {
                input(ExplorerCoreString {
                    data: root.data,
                    len: root.len,
                })
            }?);
        }
        // SAFETY: home is a caller-owned readable UTF-8 range.
        let home = unsafe { input(home) }?;
        let state = Box::new(ExplorerThumbnailPolicy(ThumbnailPolicy::new(owned, &home)));
        // SAFETY: transfer the new allocation to the writable output pointer.
        unsafe { *out = Box::into_raw(state) };
        Ok(())
    })
}

/// # Safety
/// `state` must be live and exclusively accessible; `out` must be writable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_policy_clone(
    state: *const ExplorerThumbnailPolicy,
    out: *mut *mut ExplorerThumbnailPolicy,
) -> i32 {
    status(|| {
        if state.is_null() || out.is_null() {
            return Err(INVALID);
        }
        // SAFETY: caller holds a live state and writable output, with no concurrent mutation.
        unsafe { *out = Box::into_raw(Box::new(ExplorerThumbnailPolicy((*state).0.clone()))) };
        Ok(())
    })
}

/// # Safety
/// `state` is null or a live allocation returned by new/clone, freed exactly once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_policy_free(state: *mut ExplorerThumbnailPolicy) {
    if !state.is_null() {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            // SAFETY: ownership is transferred back exactly once.
            drop(unsafe { Box::from_raw(state) });
        }));
    }
}

/// # Safety
/// `state` is live and exclusive; `json` is a readable UTF-8 range.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_policy_load(
    state: *mut ExplorerThumbnailPolicy,
    json: ExplorerCoreString,
) -> i32 {
    status(|| {
        if state.is_null() || json.len > MAX_STATE_BYTES {
            return Err(INVALID);
        }
        // SAFETY: copy the caller's input before borrowing state mutably.
        let json = unsafe { input(json) }?;
        // SAFETY: the caller owns this live state exclusively for the call.
        if unsafe { (*state).0.load_json(&json) } {
            Ok(())
        } else {
            Err(INVALID)
        }
    })
}

/// # Safety
/// `state` is live and exclusive, and `path` is a readable UTF-8 range.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_policy_load_file(
    state: *mut ExplorerThumbnailPolicy,
    path: ExplorerCoreString,
) -> i32 {
    status(|| {
        if state.is_null() {
            return Err(INVALID);
        }
        // SAFETY: path is valid for this call, as required by the caller.
        let path = unsafe { input(path) }?;
        let json = thumbnail_policy_storage::load(std::path::Path::new(&path))
            .map_err(|_| INVALID)?
            .unwrap_or_else(|| "{\"version\":1,\"modes\":[],\"history\":[]}".to_owned());
        // SAFETY: caller provides exclusive access to a live state.
        if unsafe { (*state).0.load_json(&json) } {
            Ok(())
        } else {
            Err(INVALID)
        }
    })
}

/// # Safety
/// `state` is live without concurrent mutation, and `path` is a readable UTF-8 range.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_policy_save_file(
    state: *const ExplorerThumbnailPolicy,
    path: ExplorerCoreString,
) -> i32 {
    status(|| {
        if state.is_null() {
            return Err(INVALID);
        }
        // SAFETY: path is valid for this call, as required by the caller.
        let path = unsafe { input(path) }?;
        // SAFETY: caller provides a live state without concurrent mutation.
        let json = unsafe { (*state).0.save_json() };
        thumbnail_policy_storage::save(std::path::Path::new(&path), &json).map_err(|_| INVALID)
    })
}

/// # Safety
/// `state` is live without concurrent mutation; `out` is writable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_policy_save(
    state: *const ExplorerThumbnailPolicy,
    out: *mut ExplorerCoreBytes,
) -> i32 {
    status(|| {
        if state.is_null() || out.is_null() {
            return Err(INVALID);
        }
        // SAFETY: the caller supplies a valid writable output.
        unsafe {
            *out = ExplorerCoreBytes {
                data: ptr::null_mut(),
                len: 0,
            }
        };
        // SAFETY: the caller supplies a live state with no concurrent mutation.
        let bytes = unsafe { (*state).0.save_json() }
            .into_bytes()
            .into_boxed_slice();
        if bytes.len() > MAX_STATE_BYTES {
            return Err(INVALID);
        }
        let len = bytes.len();
        let data = Box::into_raw(bytes).cast::<u8>();
        // SAFETY: transfer ownership of the serialized bytes to the caller.
        unsafe { *out = ExplorerCoreBytes { data, len } };
        Ok(())
    })
}

/// # Safety
/// Buffer must be the unchanged output of a successful save, released exactly once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_core_bytes_free(bytes: ExplorerCoreBytes) {
    if !bytes.data.is_null() {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            let raw = ptr::slice_from_raw_parts_mut(bytes.data, bytes.len);
            // SAFETY: this exact boxed slice was transferred by save.
            drop(unsafe { Box::from_raw(raw) });
        }));
    }
}

/// # Safety
/// State must be live and exclusive; path must be readable UTF-8. Day is a Julian day.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_policy_record_visit(
    state: *mut ExplorerThumbnailPolicy,
    path: ExplorerCoreString,
    day: i64,
) -> i32 {
    status(|| {
        if state.is_null() {
            return Err(INVALID);
        }
        // SAFETY: inputs remain readable throughout the call.
        let path = unsafe { input(path) }?;
        // SAFETY: caller supplies exclusive access to live policy.
        if unsafe { (*state).0.record_visit_day(&path, policy_day(day)) } {
            Ok(())
        } else {
            Err(INVALID)
        }
    })
}

/// # Safety
/// State must be live and exclusive; path must be readable UTF-8.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_policy_set_mode(
    state: *mut ExplorerThumbnailPolicy,
    path: ExplorerCoreString,
    mode: i32,
) -> i32 {
    status(|| {
        if state.is_null() {
            return Err(INVALID);
        }
        let mode = match mode {
            0 => Mode::Automatic,
            1 => Mode::Always,
            2 => Mode::OnOpen,
            _ => return Err(INVALID),
        };
        // SAFETY: path is caller-provided readable UTF-8.
        let path = unsafe { input(path) }?;
        // SAFETY: caller supplies exclusive access to live policy.
        if unsafe { (*state).0.set_mode(&path, mode) } {
            Ok(())
        } else {
            Err(INVALID)
        }
    })
}

/// # Safety
/// State must be live with no concurrent mutation; path readable and out writable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_policy_mode(
    state: *const ExplorerThumbnailPolicy,
    path: ExplorerCoreString,
    out: *mut i32,
) -> i32 {
    status(|| {
        if state.is_null() || out.is_null() {
            return Err(INVALID);
        }
        // SAFETY: input is readable for this call.
        let path = unsafe { input(path) }?;
        // SAFETY: caller supplies live shared state and writable output.
        unsafe { *out = (*state).0.mode(&path) as i32 };
        Ok(())
    })
}

/// # Safety
/// State must be live and exclusive; inputs readable and out writable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_policy_should_prepare(
    state: *mut ExplorerThumbnailPolicy,
    path: ExplorerCoreString,
    today: i64,
    out: *mut bool,
) -> i32 {
    status(|| {
        if state.is_null() || out.is_null() {
            return Err(INVALID);
        }
        // SAFETY: input ranges remain readable for this call.
        let path = unsafe { input(path) }?;
        // SAFETY: caller supplies live exclusive state and writable output.
        unsafe { *out = (*state).0.should_prepare_day(&path, policy_day(today)) };
        Ok(())
    })
}

/// # Safety
/// State must be live and exclusive; out must be writable. Today is a Julian day.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_policy_roots(
    state: *mut ExplorerThumbnailPolicy,
    today: i64,
    out: *mut *mut ExplorerThumbnailRoots,
) -> i32 {
    status(|| {
        if state.is_null() || out.is_null() {
            return Err(INVALID);
        }
        // SAFETY: caller provides exclusive access to the live policy.
        let strings = unsafe { (*state).0.prepared_roots_day(policy_day(today)) };
        let views = strings
            .iter()
            .map(|s| ExplorerCoreString {
                data: s.as_ptr(),
                len: s.len(),
            })
            .collect();
        let roots = Box::new(ExplorerThumbnailRoots {
            _strings: strings,
            views,
        });
        // SAFETY: transfer ownership of the entire independent snapshot.
        unsafe { *out = Box::into_raw(roots) };
        Ok(())
    })
}

/// # Safety
/// Roots must be a live roots snapshot; the returned views expire when it is freed.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_roots_view(
    roots: *const ExplorerThumbnailRoots,
) -> ExplorerCoreStringList {
    catch_unwind(AssertUnwindSafe(|| {
        if roots.is_null() {
            return ExplorerCoreStringList {
                items: ptr::null(),
                len: 0,
            };
        }
        // SAFETY: caller keeps the immutable roots snapshot alive.
        let views = unsafe { &(*roots).views };
        ExplorerCoreStringList {
            items: views.as_ptr(),
            len: views.len(),
        }
    }))
    .unwrap_or(ExplorerCoreStringList {
        items: ptr::null(),
        len: 0,
    })
}

/// # Safety
/// Roots must be null or a roots snapshot freed exactly once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_roots_free(roots: *mut ExplorerThumbnailRoots) {
    if !roots.is_null() {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            // SAFETY: caller transfers ownership back exactly once.
            drop(unsafe { Box::from_raw(roots) });
        }));
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn text(value: &str) -> ExplorerCoreString {
        ExplorerCoreString {
            data: value.as_ptr(),
            len: value.len(),
        }
    }

    #[test]
    fn rejects_null_invalid_utf8_and_oversized_ranges_without_mutation() {
        // SAFETY: every non-null range/output below points to a live local allocation.
        unsafe {
            let mut state = ptr::null_mut();
            assert_eq!(
                explorer_thumbnail_policy_new(ptr::null(), 1, text("/home/test"), &mut state),
                INVALID
            );
            assert_eq!(
                explorer_thumbnail_policy_new(ptr::null(), 0, text("/home/test"), &mut state),
                OK
            );
            assert_eq!(
                explorer_thumbnail_policy_set_mode(state, text("/safe"), 1),
                OK
            );
            let malformed = [0xff];
            assert_eq!(
                explorer_thumbnail_policy_set_mode(
                    state,
                    ExplorerCoreString {
                        data: malformed.as_ptr(),
                        len: 1
                    },
                    2
                ),
                INVALID
            );
            assert_eq!(
                explorer_thumbnail_policy_set_mode(state, text("/safe"), 99),
                INVALID
            );
            assert_eq!(explorer_thumbnail_policy_load(state, text("{")), INVALID);
            assert_eq!(
                explorer_thumbnail_policy_load(
                    state,
                    ExplorerCoreString {
                        data: ptr::null(),
                        len: MAX_STATE_BYTES + 1
                    }
                ),
                INVALID
            );
            let mut mode = 0;
            assert_eq!(
                explorer_thumbnail_policy_mode(state, text("/safe"), &mut mode),
                OK
            );
            assert_eq!(mode, 1);
            assert_eq!(
                explorer_thumbnail_policy_mode(state, text("/safe"), ptr::null_mut()),
                INVALID
            );
            assert_eq!(
                explorer_thumbnail_policy_record_visit(ptr::null_mut(), text("/safe"), 2461347),
                INVALID
            );
            explorer_thumbnail_policy_free(state);
        }
    }

    #[test]
    fn cloned_state_and_owned_roots_survive_source_mutation_and_destruction() {
        // SAFETY: handles and outputs are live, ranges are valid UTF-8, each owned result is freed once.
        unsafe {
            let mut original = ptr::null_mut();
            assert_eq!(
                explorer_thumbnail_policy_new(ptr::null(), 0, text("/home/test"), &mut original),
                OK
            );
            assert_eq!(
                explorer_thumbnail_policy_set_mode(original, text("/照片"), 1),
                OK
            );
            let mut copy = ptr::null_mut();
            assert_eq!(explorer_thumbnail_policy_clone(original, &mut copy), OK);
            let mut snapshot = ptr::null_mut();
            assert_eq!(
                explorer_thumbnail_policy_roots(copy, 2461347, &mut snapshot),
                OK
            );
            assert_eq!(
                explorer_thumbnail_policy_set_mode(copy, text("/照片"), 2),
                OK
            );
            explorer_thumbnail_policy_free(original);
            explorer_thumbnail_policy_free(copy);
            let batch = explorer_thumbnail_roots_view(snapshot);
            assert_eq!(batch.len, 1);
            let value = &*batch.items;
            assert_eq!(
                slice::from_raw_parts(value.data, value.len),
                "/照片".as_bytes()
            );
            explorer_thumbnail_roots_free(snapshot);
        }
    }

    #[test]
    fn serialized_owned_buffer_can_be_loaded_into_an_independent_state() {
        // SAFETY: all allocations are owned, input/output ranges do not overlap state, releases occur once.
        unsafe {
            let mut state = ptr::null_mut();
            assert_eq!(
                explorer_thumbnail_policy_new(ptr::null(), 0, text("/home/test"), &mut state),
                OK
            );
            for day in [2461345, 2461346, 2461347] {
                assert_eq!(
                    explorer_thumbnail_policy_record_visit(state, text("/learned"), day),
                    OK
                );
            }
            let mut prepared = false;
            assert_eq!(
                explorer_thumbnail_policy_should_prepare(
                    state,
                    text("/learned/file"),
                    2461347,
                    &mut prepared
                ),
                OK
            );
            assert!(prepared);
            let mut bytes = ExplorerCoreBytes {
                data: ptr::null_mut(),
                len: 0,
            };
            assert_eq!(explorer_thumbnail_policy_save(state, &mut bytes), OK);
            explorer_thumbnail_policy_free(state);
            let mut restored = ptr::null_mut();
            assert_eq!(
                explorer_thumbnail_policy_new(ptr::null(), 0, text("/home/test"), &mut restored),
                OK
            );
            assert_eq!(
                explorer_thumbnail_policy_load(
                    restored,
                    ExplorerCoreString {
                        data: bytes.data,
                        len: bytes.len
                    }
                ),
                OK
            );
            explorer_core_bytes_free(bytes);
            prepared = false;
            assert_eq!(
                explorer_thumbnail_policy_should_prepare(
                    restored,
                    text("/learned/file"),
                    2461347,
                    &mut prepared
                ),
                OK
            );
            assert!(prepared);
            explorer_thumbnail_policy_free(restored);
        }
    }
}
