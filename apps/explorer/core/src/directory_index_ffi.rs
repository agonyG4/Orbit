//! Borrowed native UTF-16 inputs and independently owned directory mutation plans.
#![deny(unsafe_op_in_unsafe_fn)]
use crate::directory_index::{
    DirectoryIndex, EntryField, MetadataFieldPatch, Replacement, RowsPlan, entry_field_plan,
    metadata_patch_plan,
};
use crate::ffi::ExplorerCoreString;
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::{ptr, slice, str};
pub struct ExplorerDirectoryIndex(DirectoryIndex);
pub struct ExplorerDirectoryReplacement(Replacement);
pub struct ExplorerDirectoryRows(RowsPlan);
#[repr(C)]
pub struct ExplorerDirectoryKey {
    pub(crate) data: *const u16,
    pub(crate) len: usize,
}
impl ExplorerDirectoryKey {
    /// The descriptor must reference readable, aligned UTF-16 for the call.
    pub(crate) unsafe fn units(&self) -> Result<&[u16], i32> {
        unsafe { array(self.data, self.len) }
    }
}
#[repr(C)]
pub struct ExplorerDirectoryRowsView {
    rows: *const isize,
    len: usize,
    epoch: u64,
}
fn status(f: impl FnOnce() -> Result<(), i32>) -> i32 {
    match catch_unwind(AssertUnwindSafe(f)) {
        Ok(Ok(())) => 0,
        Ok(Err(e)) => e,
        Err(_) => 2,
    }
}
unsafe fn array<'a, T>(p: *const T, len: usize) -> Result<&'a [T], i32> {
    if len > isize::MAX as usize / size_of::<T>() || (p.is_null() && len != 0) {
        return Err(1);
    }
    if len == 0 {
        Ok(&[])
    } else {
        // SAFETY: caller supplies readable aligned input for this length.
        Ok(unsafe { slice::from_raw_parts(p, len) })
    }
}
unsafe fn output_array<'a, T>(p: *mut T, len: usize) -> Result<&'a mut [T], i32> {
    if len > isize::MAX as usize / size_of::<T>() || (p.is_null() && len != 0) {
        return Err(1);
    }
    if len == 0 {
        Ok(&mut [])
    } else {
        // SAFETY: caller supplies a separate writable output range for this length.
        Ok(unsafe { slice::from_raw_parts_mut(p, len) })
    }
}
unsafe fn utf8(value: &ExplorerCoreString) -> Result<&str, i32> {
    // SAFETY: the caller provides each borrowed descriptor range for the call.
    let bytes = unsafe { array(value.data, value.len)? };
    str::from_utf8(bytes).map_err(|_| 1)
}
unsafe fn keys<'a>(
    paths: *const ExplorerDirectoryKey,
    count: usize,
) -> Result<Vec<&'a [u16]>, i32> {
    if count > i32::MAX as usize {
        return Err(1);
    }
    // SAFETY: caller supplies readable descriptors and nested UTF-16 ranges.
    unsafe { array(paths, count)? }
        .iter()
        .map(|p| unsafe { p.units() })
        .collect()
}
#[unsafe(no_mangle)]
pub extern "C" fn explorer_directory_index_new() -> *mut ExplorerDirectoryIndex {
    catch_unwind(|| Box::into_raw(Box::new(ExplorerDirectoryIndex(DirectoryIndex::default()))))
        .unwrap_or(ptr::null_mut())
}
/// # Safety
/// Null or a live returned state; free once after all calls finish.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_directory_index_free(state: *mut ExplorerDirectoryIndex) {
    if !state.is_null() {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            // SAFETY: caller transfers ownership back exactly once.
            drop(unsafe { Box::from_raw(state) });
        }));
    }
}
/// # Safety
/// Null or live shared state with no concurrent mutation/free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_directory_generation(
    state: *const ExplorerDirectoryIndex,
) -> u64 {
    if state.is_null() {
        0
    } else {
        // SAFETY: caller retains the live shared state for this read.
        unsafe { (*state).0.generation() }
    }
}
/// # Safety
/// Null or live shared state with no concurrent mutation/free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_directory_epoch(state: *const ExplorerDirectoryIndex) -> u64 {
    if state.is_null() {
        0
    } else {
        // SAFETY: caller retains the live shared state for this read.
        unsafe { (*state).0.epoch() }
    }
}
/// # Safety
/// Null or live shared state with no concurrent mutation/free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_directory_count(state: *const ExplorerDirectoryIndex) -> usize {
    if state.is_null() {
        0
    } else {
        // SAFETY: caller retains the live shared state for this read.
        unsafe { (*state).0.len() }
    }
}
/// # Safety
/// Null or live shared state, no concurrent mutation/free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_directory_accepts_replace(
    state: *const ExplorerDirectoryIndex,
    generation: u64,
) -> bool {
    // SAFETY: a non-null pointer is live/shared for this field-only read.
    !state.is_null() && unsafe { (*state).0.accepts_replace(generation) }
}
/// # Safety
/// Null or live shared state, no concurrent mutation/free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_directory_accepts_update(
    state: *const ExplorerDirectoryIndex,
    generation: u64,
) -> bool {
    // SAFETY: a non-null pointer is live/shared for this field-only read.
    !state.is_null() && unsafe { (*state).0.accepts_update(generation) }
}
/// # Safety
/// Live exclusive state; no concurrent calls or free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_directory_begin_structural_change(
    state: *mut ExplorerDirectoryIndex,
) -> bool {
    !state.is_null() && unsafe { (*state).0.begin_structural_change() }
}
/// # Safety
/// Live exclusive state; a matching begin call must have succeeded.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_directory_end_structural_change(
    state: *mut ExplorerDirectoryIndex,
) {
    if !state.is_null() {
        unsafe { (*state).0.end_structural_change() };
    }
}
/// # Safety
/// Null or live shared state with no concurrent mutation/free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_directory_is_structural_change(
    state: *const ExplorerDirectoryIndex,
) -> bool {
    !state.is_null() && unsafe { (*state).0.is_structural_change() }
}
/// # Safety
/// Live shared state, readable path and separate writable output.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_directory_find(
    state: *const ExplorerDirectoryIndex,
    path: ExplorerDirectoryKey,
    generation: u64,
    check_generation: bool,
    out: *mut isize,
) -> i32 {
    status(|| {
        if state.is_null() || out.is_null() {
            return Err(1);
        }
        // SAFETY: caller supplies readable key/state and separate writable output.
        unsafe {
            let path = array(path.data, path.len)?;
            let state = &(*state).0;
            *out = if check_generation && !state.accepts_update(generation) {
                -1
            } else {
                state.find(path).map_or(-1, |row| row as isize)
            };
        }
        Ok(())
    })
}
/// # Safety
/// Live shared state, readable key array, separate writable output. See directory_index_core.h.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_directory_prepare_replace(
    state: *const ExplorerDirectoryIndex,
    generation: u64,
    paths: *const ExplorerDirectoryKey,
    count: usize,
    out: *mut *mut ExplorerDirectoryReplacement,
) -> i32 {
    status(|| {
        if state.is_null() || out.is_null() {
            return Err(1);
        }
        // SAFETY: caller supplies readable keys/state and a separate writable output.
        unsafe {
            let paths = keys(paths, count)?;
            let state = &(*state).0;
            let plan = if !state.accepts_replace(generation) {
                None
            } else {
                state.prepare_replace(paths.iter().map(|p| p.to_vec()).collect(), generation)
            };
            *out = plan.map_or(ptr::null_mut(), |plan| {
                Box::into_raw(Box::new(ExplorerDirectoryReplacement(plan)))
            });
        }
        Ok(())
    })
}
/// # Safety
/// Live exclusive state and replacement; separate writable output, no concurrent calls/free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_directory_commit_replace(
    state: *mut ExplorerDirectoryIndex,
    plan: *mut ExplorerDirectoryReplacement,
    accepted: *mut bool,
) -> i32 {
    status(|| {
        if state.is_null() || plan.is_null() || accepted.is_null() {
            return Err(1);
        }
        // SAFETY: caller supplies exclusive live handles and a separate writable output.
        unsafe {
            *accepted = (*state).0.commit_replace(&mut (*plan).0);
        }
        Ok(())
    })
}
/// # Safety
/// Null or a returned owned replacement, freed once after calls finish.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_directory_replacement_free(
    plan: *mut ExplorerDirectoryReplacement,
) {
    if !plan.is_null() {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            // SAFETY: caller transfers ownership back exactly once.
            drop(unsafe { Box::from_raw(plan) });
        }));
    }
}
/// # Safety
/// Live shared state, readable key array and separate writable output.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_directory_plan(
    state: *const ExplorerDirectoryIndex,
    kind: i32,
    generation: u64,
    paths: *const ExplorerDirectoryKey,
    count: usize,
    out: *mut *mut ExplorerDirectoryRows,
) -> i32 {
    status(|| {
        if state.is_null() || out.is_null() || !(0..=1).contains(&kind) {
            return Err(1);
        }
        // SAFETY: caller supplies readable inputs and separate writable output.
        unsafe {
            let paths = keys(paths, count)?;
            let state = &(*state).0;
            let plan = if kind == 0 {
                state.metadata_plan(&paths, generation)
            } else {
                state.removal_plan(&paths, generation)
            };
            *out = plan.map_or(ptr::null_mut(), |plan| {
                Box::into_raw(Box::new(ExplorerDirectoryRows(plan)))
            });
        }
        Ok(())
    })
}
/// # Safety
/// Null or a live plan; retain it until all borrowed row views expire.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_directory_rows_view(
    plan: *const ExplorerDirectoryRows,
) -> ExplorerDirectoryRowsView {
    if plan.is_null() {
        return ExplorerDirectoryRowsView {
            rows: ptr::null(),
            len: 0,
            epoch: 0,
        };
    }
    // SAFETY: caller retains the live plan through every row view use.
    let plan = unsafe { &(*plan).0 };
    ExplorerDirectoryRowsView {
        rows: plan.rows.as_ptr(),
        len: plan.rows.len(),
        epoch: plan.epoch,
    }
}

/// # Safety
/// Keys and their UTF-8 ranges must be readable; output and output_len must be
/// writable and separate from the inputs. The output capacity must cover all
/// supported metadata fields.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_directory_metadata_patch_plan(
    keys: *const ExplorerCoreString,
    count: usize,
    output: *mut MetadataFieldPatch,
    output_capacity: usize,
    output_len: *mut usize,
) -> i32 {
    status(|| {
        if output_len.is_null() {
            return Err(1);
        }
        // SAFETY: caller provides readable key descriptors and nested UTF-8 ranges.
        let keys = unsafe { array(keys, count)? }
            .iter()
            .map(|key| unsafe { utf8(key) })
            .collect::<Result<Vec<_>, _>>()?;
        let plan = metadata_patch_plan(&keys);
        if plan.len() > output_capacity {
            return Err(1);
        }
        // SAFETY: output ranges are separate, writable, and sized by the caller.
        let output = unsafe { output_array(output, output_capacity)? };
        output[..plan.len()].copy_from_slice(&plan);
        // SAFETY: checked non-null above; caller provides one writable usize.
        unsafe { *output_len = plan.len() };
        Ok(())
    })
}

/// # Safety
/// Keys and nested UTF-8 ranges plus the UTF-16 path must be readable. Outputs
/// must be writable and separate from inputs; capacity must fit all 32 fields.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_directory_entry_field_plan(
    keys: *const ExplorerCoreString,
    count: usize,
    file_path: ExplorerDirectoryKey,
    include: *mut bool,
    output: *mut EntryField,
    output_capacity: usize,
    output_len: *mut usize,
) -> i32 {
    status(|| {
        if include.is_null() || output_len.is_null() || output_capacity < 32 {
            return Err(1);
        }
        // SAFETY: caller provides readable key descriptors, UTF-8 names, and path.
        let keys = unsafe { array(keys, count)? }
            .iter()
            .map(|key| unsafe { utf8(key) })
            .collect::<Result<Vec<_>, _>>()?;
        // SAFETY: the borrowed UTF-16 path is valid for this call.
        let path = unsafe { file_path.units()? };
        let (should_include, plan) = entry_field_plan(&keys, path);
        // SAFETY: output ranges are separate writable caller-owned memory.
        let output = unsafe { output_array(output, output_capacity)? };
        output[..plan.len()].copy_from_slice(&plan);
        // SAFETY: required output pointers were checked above.
        unsafe {
            *include = should_include;
            *output_len = plan.len();
        }
        Ok(())
    })
}
/// # Safety
/// Live exclusive state and removal plan; separate writable output. See directory_index_core.h.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_directory_remove_step(
    state: *mut ExplorerDirectoryIndex,
    plan: *mut ExplorerDirectoryRows,
    accepted: *mut bool,
) -> i32 {
    status(|| {
        if state.is_null() || plan.is_null() || accepted.is_null() {
            return Err(1);
        }
        // SAFETY: caller supplies exclusive live handles and a separate writable output.
        unsafe {
            if !(*plan).0.removal {
                return Err(1);
            }
            *accepted = (*state).0.remove_step(&mut (*plan).0);
        }
        Ok(())
    })
}
/// # Safety
/// Null or returned owned row plan; free once after borrowed views/calls finish.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_directory_rows_free(plan: *mut ExplorerDirectoryRows) {
    if !plan.is_null() {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            // SAFETY: caller transfers ownership back exactly once.
            drop(unsafe { Box::from_raw(plan) });
        }));
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    fn utf8_key(value: &[u8]) -> ExplorerCoreString {
        ExplorerCoreString {
            data: value.as_ptr(),
            len: value.len(),
        }
    }
    fn key(s: &[u16]) -> ExplorerDirectoryKey {
        ExplorerDirectoryKey {
            data: s.as_ptr(),
            len: s.len(),
        }
    }
    #[test]
    fn metadata_patch_ffi_returns_supported_field_role_pairs_in_order() {
        // SAFETY: all key bytes, descriptors and output storage remain live for the call.
        unsafe {
            assert_eq!(std::mem::size_of::<MetadataFieldPatch>(), 8);
            assert_eq!(std::mem::align_of::<MetadataFieldPatch>(), 4);
            let names = [
                b"fileRemote".as_slice(),
                b"fileSize".as_slice(),
                b"filePath".as_slice(),
                b"fileKind".as_slice(),
            ];
            let keys: Vec<_> = names.iter().map(|name| utf8_key(name)).collect();
            let mut output = [MetadataFieldPatch {
                field: -1,
                role: -1,
            }; 22];
            let mut output_len = usize::MAX;
            assert_eq!(
                explorer_directory_metadata_patch_plan(
                    keys.as_ptr(),
                    keys.len(),
                    output.as_mut_ptr(),
                    output.len(),
                    &mut output_len,
                ),
                0
            );
            assert_eq!(output_len, 3);
            assert_eq!(
                output[..output_len]
                    .iter()
                    .map(|patch| (patch.field, patch.role))
                    .collect::<Vec<_>>(),
                vec![(6, 263), (8, 265), (10, 267)]
            );
        }
    }
    #[test]
    fn metadata_patch_ffi_rejects_bad_capacity_and_utf8_without_writing_outputs() {
        // SAFETY: malformed key data is intentional; all referenced storage remains live.
        unsafe {
            let name = b"fileName";
            let keys = [utf8_key(name)];
            let mut output = [MetadataFieldPatch {
                field: -1,
                role: -1,
            }; 1];
            let mut output_len = 77;
            assert_eq!(
                explorer_directory_metadata_patch_plan(
                    keys.as_ptr(),
                    keys.len(),
                    output.as_mut_ptr(),
                    0,
                    &mut output_len,
                ),
                1
            );
            assert_eq!(
                output[0],
                MetadataFieldPatch {
                    field: -1,
                    role: -1
                }
            );
            assert_eq!(output_len, 77);

            let invalid = [0xff];
            let bad_keys = [utf8_key(&invalid)];
            assert_eq!(
                explorer_directory_metadata_patch_plan(
                    bad_keys.as_ptr(),
                    bad_keys.len(),
                    output.as_mut_ptr(),
                    output.len(),
                    &mut output_len,
                ),
                1
            );
            assert_eq!(output_len, 77);
        }
    }
    unsafe fn replacement(state: *mut ExplorerDirectoryIndex, paths: &[Vec<u16>], generation: u64) {
        let views: Vec<_> = paths.iter().map(|p| key(p)).collect();
        let mut plan = ptr::null_mut();
        // SAFETY: inputs and outputs stay live through the call; handle is freed exactly once.
        unsafe {
            assert_eq!(
                explorer_directory_prepare_replace(
                    state,
                    generation,
                    views.as_ptr(),
                    views.len(),
                    &mut plan
                ),
                0
            );
            assert!(!plan.is_null());
            let mut accepted = false;
            assert_eq!(
                explorer_directory_commit_replace(state, plan, &mut accepted),
                0
            );
            assert!(accepted);
            explorer_directory_replacement_free(plan);
        }
    }
    #[test]
    fn exact_utf16_queries_and_owned_plans_survive_source_and_state_release() {
        // SAFETY: live handles and readable inputs; owned plans are freed after their last borrowed use.
        unsafe {
            let state = explorer_directory_index_new();
            let paths = vec![vec![0xd800], vec![0xdc00], vec![0, 0xfeff], vec![0xd800]];
            replacement(state, &paths, 4);
            drop(paths);
            let mut row = -1;
            assert_eq!(
                explorer_directory_find(state, key(&[0xdc00]), 4, true, &mut row),
                0
            );
            assert_eq!(row, 1);
            let queries = [key(&[0xd800]), key(&[0, 0xfeff])];
            let mut plan = ptr::null_mut();
            assert_eq!(
                explorer_directory_plan(state, 1, 4, queries.as_ptr(), 2, &mut plan),
                0
            );
            explorer_directory_index_free(state);
            let rows = explorer_directory_rows_view(plan);
            assert_eq!(slice::from_raw_parts(rows.rows, rows.len), [3, 2, 0]);
            explorer_directory_rows_free(plan);
        }
    }
    #[test]
    fn malformed_ranges_and_wrong_plan_kinds_leave_state_and_outputs_unchanged() {
        // SAFETY: deliberate null/invalid descriptors are rejected; live inputs/outputs remain valid.
        unsafe {
            let state = explorer_directory_index_new();
            let mut replacement = ptr::null_mut();
            assert_eq!(
                explorer_directory_prepare_replace(state, 1, ptr::null(), 1, &mut replacement),
                1
            );
            let bad = [ExplorerDirectoryKey {
                data: ptr::null(),
                len: 1,
            }];
            assert_eq!(
                explorer_directory_prepare_replace(state, 1, bad.as_ptr(), 1, &mut replacement),
                1
            );
            assert!(replacement.is_null());
            assert_eq!(explorer_directory_count(state), 0);
            let mut row = 99;
            assert_eq!(
                explorer_directory_find(
                    state,
                    ExplorerDirectoryKey {
                        data: ptr::null(),
                        len: usize::MAX
                    },
                    0,
                    false,
                    &mut row
                ),
                1
            );
            assert_eq!(row, 99);
            assert_eq!(
                explorer_directory_find(state, key(&[]), 0, false, ptr::null_mut()),
                1
            );
            let mut plan = ptr::null_mut();
            assert_eq!(
                explorer_directory_plan(state, 99, 0, ptr::null(), 0, &mut plan),
                1
            );
            assert_eq!(
                explorer_directory_plan(state, 0, 0, ptr::null(), 0, &mut plan),
                0
            );
            let mut accepted = true;
            assert_eq!(
                explorer_directory_remove_step(state, plan, &mut accepted),
                1
            );
            assert!(accepted);
            assert_eq!(explorer_directory_epoch(state), 0);
            explorer_directory_rows_free(plan);
            explorer_directory_index_free(state);
        }
    }
    #[test]
    fn stale_generations_and_replayed_replacements_cannot_mutate_current_rows() {
        // SAFETY: handles, key buffers and outputs remain live through every call and view use.
        unsafe {
            let state = explorer_directory_index_new();
            replacement(state, &[vec![1]], 7);
            let mut stale = ptr::null_mut();
            assert_eq!(
                explorer_directory_prepare_replace(state, 6, ptr::null(), 0, &mut stale),
                0
            );
            assert!(stale.is_null());
            let queries = [key(&[1])];
            let mut rows = ptr::null_mut();
            assert_eq!(
                explorer_directory_plan(state, 0, 6, queries.as_ptr(), 1, &mut rows),
                0
            );
            assert!(rows.is_null());
            let mut next = ptr::null_mut();
            assert_eq!(
                explorer_directory_prepare_replace(state, 7, queries.as_ptr(), 1, &mut next),
                0
            );
            let mut accepted = false;
            assert_eq!(
                explorer_directory_commit_replace(state, next, &mut accepted),
                0
            );
            assert!(accepted);
            assert_eq!(
                explorer_directory_commit_replace(state, next, &mut accepted),
                0
            );
            assert!(!accepted);
            explorer_directory_replacement_free(next);
            explorer_directory_index_free(state);
        }
    }
}
