//! Synchronous, owned Recent batches and Qt lifecycle transitions.
#![deny(unsafe_op_in_unsafe_fn)]

use crate::desktop::DesktopApplication;
use crate::desktop_ffi::{ExplorerDesktopCatalog, strings};
use crate::recent::{self, Platform, RecentRecord, SourcePaths};
use crate::{ExplorerCoreBytes, ExplorerCoreString, ExplorerCoreStringList};
use std::collections::HashMap;
use std::ffi::c_void;
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::path::Path;
use std::{ptr, slice, str};

const OK: i32 = 0;
const INVALID: i32 = 1;
const PANIC: i32 = 2;

#[repr(C)]
pub struct ExplorerRecentRecord {
    pub file_name: ExplorerCoreString,
    pub path: ExplorerCoreString,
    pub file_url: ExplorerCoreString,
    pub kind: ExplorerCoreString,
    pub preview_url: ExplorerCoreString,
    pub icon_name: ExplorerCoreString,
    pub source: ExplorerCoreString,
    pub modified_iso: ExplorerCoreString,
    pub size: i64,
    pub modified_ms: i64,
    pub last_accessed: i64,
    pub is_dir: bool,
    pub executable: bool,
    pub hidden: bool,
    pub has_modified: bool,
    pub has_file_url: bool,
    pub has_preview_url: bool,
    pub native_preview: bool,
}
#[repr(C)]
pub struct ExplorerRecentPlatform {
    pub context: *mut c_void,
    pub local_path: Option<
        unsafe extern "C" fn(*mut c_void, ExplorerCoreString, *mut ExplorerCoreString) -> i32,
    >,
    pub timestamp: Option<unsafe extern "C" fn(*mut c_void, ExplorerCoreString) -> i64>,
}
#[repr(C)]
pub struct ExplorerRecentFallbackFacts {
    pub name: ExplorerCoreString,
    pub suffix: ExplorerCoreString,
    pub executable: bool,
    pub size: i64,
}
#[repr(C)]
pub struct ExplorerRecentRecordList {
    pub items: *const ExplorerRecentRecord,
    pub len: usize,
}
#[repr(C)]
pub struct ExplorerRecentKey {
    pub path: ExplorerCoreString,
    pub source: ExplorerCoreString,
    pub last_accessed: i64,
}
#[repr(C)]
pub struct ExplorerRecentIndices {
    pub items: *mut usize,
    pub len: usize,
}

pub struct ExplorerRecentRecords {
    _records: Vec<RecentRecord>,
    views: Vec<ExplorerRecentRecord>,
}

impl ExplorerRecentRecords {
    fn into_raw(records: Vec<RecentRecord>) -> *mut Self {
        let views = records.iter().map(record_view).collect();
        Box::into_raw(Box::new(Self {
            _records: records,
            views,
        }))
    }
}

fn status(f: impl FnOnce() -> Result<(), i32>) -> i32 {
    match catch_unwind(AssertUnwindSafe(f)) {
        Ok(Ok(())) => OK,
        Ok(Err(error)) => error,
        Err(_) => PANIC,
    }
}
fn view(text: &str) -> ExplorerCoreString {
    ExplorerCoreString {
        data: text.as_ptr(),
        len: text.len(),
    }
}
unsafe fn array<'a, T>(data: *const T, len: usize) -> Result<&'a [T], i32> {
    if len > isize::MAX as usize / size_of::<T>() || (data.is_null() && len != 0) {
        return Err(INVALID);
    }
    if len == 0 {
        Ok(&[])
    } else {
        // SAFETY: each export requires a live aligned readable array for the supplied count.
        Ok(unsafe { slice::from_raw_parts(data, len) })
    }
}
unsafe fn text(value: &ExplorerCoreString) -> Result<String, i32> {
    // SAFETY: the calling export requires this readable byte range.
    let bytes = unsafe { array(value.data, value.len) }?;
    str::from_utf8(bytes)
        .map(str::to_owned)
        .map_err(|_| INVALID)
}
fn record_view(record: &RecentRecord) -> ExplorerRecentRecord {
    ExplorerRecentRecord {
        file_name: view(&record.file_name),
        path: view(&record.path),
        file_url: view(record.file_url.as_deref().unwrap_or_default()),
        kind: view(&record.kind),
        preview_url: view(record.preview_url.as_deref().unwrap_or_default()),
        icon_name: view(&record.icon_name),
        source: view(&record.source),
        modified_iso: view(""),
        size: record.size,
        modified_ms: record.modified_ms.unwrap_or_default(),
        last_accessed: record.last_accessed,
        is_dir: record.is_dir,
        executable: record.executable,
        hidden: record.hidden,
        has_modified: record.modified_ms.is_some(),
        has_file_url: record.file_url.is_some(),
        has_preview_url: record.preview_url.is_some(),
        native_preview: record.native_preview,
    }
}
unsafe fn read_record(record: &ExplorerRecentRecord) -> Result<RecentRecord, i32> {
    // SAFETY: caller promises all string ranges in the record are readable.
    unsafe {
        Ok(RecentRecord {
            file_name: text(&record.file_name)?,
            path: text(&record.path)?,
            file_url: record
                .has_file_url
                .then(|| text(&record.file_url))
                .transpose()?,
            kind: text(&record.kind)?,
            preview_url: record
                .has_preview_url
                .then(|| text(&record.preview_url))
                .transpose()?,
            icon_name: text(&record.icon_name)?,
            source: text(&record.source)?,
            size: record.size,
            modified_ms: record.has_modified.then_some(record.modified_ms),
            last_accessed: record.last_accessed,
            is_dir: record.is_dir,
            executable: record.executable,
            hidden: record.hidden,
            native_preview: record.native_preview,
        })
    }
}

struct QtPlatform<'a> {
    callbacks: ExplorerRecentPlatform,
    catalog: &'a ExplorerDesktopCatalog,
    roots: Vec<String>,
}

impl Platform for QtPlatform<'_> {
    fn resolve_desktop(&mut self, id: &str) -> Option<DesktopApplication> {
        let application = self.catalog.resolve(id, &self.roots);
        (!application.path.is_empty()).then_some(application)
    }
    fn local_path(&mut self, url: &str) -> Option<String> {
        let callback = self.callbacks.local_path?;
        let mut result = view("");
        // SAFETY: context is live and output writable; callback promises its returned range.
        if unsafe { callback(self.callbacks.context, view(url), &mut result) } != OK {
            return None;
        }
        // SAFETY: copy callback-owned output before the next invocation.
        unsafe { text(&result).ok() }
    }
    fn timestamp(&mut self, value: &str) -> i64 {
        self.callbacks.timestamp.map_or(0, |callback| {
            // SAFETY: load keeps callback context alive; string is borrowed only for this call.
            unsafe { callback(self.callbacks.context, view(value)) }
        })
    }
}

/// # Safety
/// Input ranges, callbacks/context and writable output follow recent_core.h for the full synchronous load.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_recent_load(
    finder: ExplorerCoreString,
    launch: ExplorerCoreString,
    xbel: ExplorerCoreString,
    limit: i32,
    callbacks: ExplorerRecentPlatform,
    catalog: *const ExplorerDesktopCatalog,
    roots: ExplorerCoreStringList,
    out: *mut *mut ExplorerRecentRecords,
) -> i32 {
    status(|| {
        if out.is_null() || catalog.is_null() {
            return Err(INVALID);
        }
        // SAFETY: all ranges and output are guaranteed by the caller.
        let paths = unsafe {
            SourcePaths {
                finder: text(&finder)?,
                launch: text(&launch)?,
                xbel: text(&xbel)?,
            }
        };
        // SAFETY: the catalog and roots are borrowed synchronously for this load.
        let mut platform = unsafe {
            QtPlatform {
                callbacks,
                catalog: &*catalog,
                roots: strings(&roots)?,
            }
        };
        let records = recent::load_sources(&paths, limit, &mut platform);
        // SAFETY: transfer ownership to the writable output.
        unsafe { *out = ExplorerRecentRecords::into_raw(records) };
        Ok(())
    })
}
/// # Safety
/// Input ranges and writable output must follow recent_core.h.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_recent_access_fallback(
    path: ExplorerCoreString,
    is_dir: bool,
    qt_facts: *const ExplorerRecentFallbackFacts,
    out: *mut *mut ExplorerRecentRecords,
) -> i32 {
    status(|| {
        if out.is_null() {
            return Err(INVALID);
        }
        // SAFETY: the caller supplies readable descriptors, optional facts and writable output.
        unsafe {
            let path = text(&path)?;
            let facts = if let Some(facts) = qt_facts.as_ref() {
                Some((
                    text(&facts.name)?,
                    text(&facts.suffix)?,
                    facts.executable,
                    facts.size,
                ))
            } else {
                None
            };
            let record = recent::access_fallback(
                path,
                is_dir,
                facts.as_ref().map(|(name, suffix, executable, size)| {
                    (name.as_str(), suffix.as_str(), *executable, *size)
                }),
            );
            *out = ExplorerRecentRecords::into_raw(vec![record]);
        }
        Ok(())
    })
}

/// # Safety
/// Records must be live; views are borrowed until records_free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_recent_records_view(
    records: *const ExplorerRecentRecords,
) -> ExplorerRecentRecordList {
    if records.is_null() {
        return ExplorerRecentRecordList {
            items: ptr::null(),
            len: 0,
        };
    }
    // SAFETY: caller holds the immutable snapshot alive.
    let records = unsafe { &*records };
    ExplorerRecentRecordList {
        items: records.views.as_ptr(),
        len: records.views.len(),
    }
}
/// # Safety
/// Records must be null or a returned allocation freed exactly once, with no remaining borrowed views.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_recent_records_free(records: *mut ExplorerRecentRecords) {
    if !records.is_null() {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            // SAFETY: ownership is transferred back exactly once.
            drop(unsafe { Box::from_raw(records) });
        }));
    }
}
/// # Safety
/// Keys and strings must be readable and output writable; no output/input overlap.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_recent_merge(
    keys: *const ExplorerRecentKey,
    count: usize,
    limit: i32,
    finder_only: bool,
    out: *mut ExplorerRecentIndices,
) -> i32 {
    status(|| {
        if out.is_null() {
            return Err(INVALID);
        }
        // SAFETY: keys form a caller-owned readable array.
        let keys = unsafe { array(keys, count) }?;
        let mut input = Vec::with_capacity(keys.len());
        for key in keys {
            // SAFETY: each key's string is readable for this call.
            let path = unsafe { text(&key.path) }?;
            // SAFETY: source obeys the same borrowed string contract.
            let source = unsafe { text(&key.source) }?;
            input.push((
                if finder_only && source != "finder" {
                    String::new()
                } else {
                    path
                },
                key.last_accessed,
            ));
        }
        let result = recent::merge_indices(&input, limit).into_boxed_slice();
        let len = result.len();
        let items = Box::into_raw(result).cast::<usize>();
        // SAFETY: transfer the boxed slice to caller output.
        unsafe { *out = ExplorerRecentIndices { items, len } };
        Ok(())
    })
}
/// # Safety
/// Indices must be the unchanged output of a successful merge, freed exactly once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_recent_indices_free(indices: ExplorerRecentIndices) {
    if !indices.items.is_null() {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            // SAFETY: reconstruct the identical boxed slice allocated by merge.
            drop(unsafe {
                Box::from_raw(ptr::slice_from_raw_parts_mut(indices.items, indices.len))
            });
        }));
    }
}
/// # Safety
/// Each record and string must be readable; output writable and not overlapping inputs.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_recent_save(
    path: ExplorerCoreString,
    records: *const ExplorerRecentRecord,
    count: usize,
    out: *mut ExplorerCoreBytes,
) -> i32 {
    status(|| {
        if out.is_null() {
            return Err(INVALID);
        }
        // SAFETY: caller supplies the entire readable array.
        let records = unsafe { array(records, count) }?;
        let mut owned = Vec::with_capacity(records.len());
        let mut dates = Vec::with_capacity(records.len());
        for record in records {
            // SAFETY: copy record string ranges before producing output.
            owned.push(unsafe { read_record(record) }?);
            // SAFETY: modified_iso is part of the same input contract.
            dates.push(unsafe { text(&record.modified_iso) }?);
        }
        // SAFETY: the path range is readable for this synchronous call.
        let path = unsafe { text(&path) }?;
        let Err(error) = recent::save_finder(Path::new(&path), &owned, &dates) else {
            // SAFETY: output is writable and separate from the inputs.
            unsafe {
                *out = ExplorerCoreBytes {
                    data: ptr::null_mut(),
                    len: 0,
                }
            };
            return Ok(());
        };
        let bytes = error.to_string().into_bytes().into_boxed_slice();
        let len = bytes.len();
        let data = Box::into_raw(bytes).cast::<u8>();
        // SAFETY: transfer ownership; release using explorer_core_bytes_free.
        unsafe { *out = ExplorerCoreBytes { data, len } };
        Ok(())
    })
}

#[derive(Default)]
pub struct ExplorerRecentState {
    next_load: u64,
    active_load: u64,
    load_overlay_slots: HashMap<String, usize>,
    persistence_generation: u64,
    active_save: u64,
    pending_save: u64,
}
#[derive(Default)]
#[repr(C)]
pub struct ExplorerRecentTransition {
    pub value: u64,
    pub accepted: bool,
    pub dispatch: bool,
    pub loading: bool,
}
impl ExplorerRecentState {
    fn overlay_slot(&mut self, path: String) -> usize {
        if self.active_load == 0 || path.is_empty() {
            return 0;
        }
        let next_slot = self.load_overlay_slots.len() + 1;
        *self.load_overlay_slots.entry(path).or_insert(next_slot)
    }

    fn transition(&mut self, event: i32, id: u64) -> Result<ExplorerRecentTransition, i32> {
        let mut result = ExplorerRecentTransition {
            accepted: true,
            ..Default::default()
        };
        match event {
            0 => {
                self.next_load = self.next_load.checked_add(1).ok_or(INVALID)?;
                self.active_load = self.next_load;
                self.load_overlay_slots.clear();
                result.value = self.active_load;
            }
            1 | 2 => {
                result.accepted = id != 0 && id == self.active_load;
                if result.accepted {
                    self.active_load = 0;
                    self.load_overlay_slots.clear();
                }
            }
            3 => {
                self.persistence_generation =
                    self.persistence_generation.checked_add(1).ok_or(INVALID)?;
                result.value = self.persistence_generation;
                result.dispatch = self.active_save == 0;
                if result.dispatch {
                    self.active_save = result.value;
                } else {
                    self.pending_save = result.value;
                }
            }
            4 => {
                result.accepted = id != 0 && id == self.active_save;
                if result.accepted {
                    self.active_save = self.pending_save;
                    self.pending_save = 0;
                    result.value = self.active_save;
                    result.dispatch = self.active_save != 0;
                }
            }
            5 => {
                result.value = self.persistence_generation;
            }
            _ => return Err(INVALID),
        }
        result.loading = self.active_load != 0;
        Ok(result)
    }
}
#[unsafe(no_mangle)]
pub extern "C" fn explorer_recent_state_new() -> *mut ExplorerRecentState {
    catch_unwind(|| Box::into_raw(Box::new(ExplorerRecentState::default())))
        .unwrap_or(ptr::null_mut())
}
/// # Safety
/// State must be null or a live state allocation freed exactly once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_recent_state_free(state: *mut ExplorerRecentState) {
    if !state.is_null() {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            // SAFETY: caller transfers state ownership back exactly once.
            drop(unsafe { Box::from_raw(state) });
        }));
    }
}
/// # Safety
/// The caller owns the live state exclusively for this call; out is writable and nonoverlapping.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_recent_transition(
    state: *mut ExplorerRecentState,
    event: i32,
    id: u64,
    out: *mut ExplorerRecentTransition,
) -> i32 {
    status(|| {
        if state.is_null() || out.is_null() {
            return Err(INVALID);
        }
        // SAFETY: caller provides exclusive state and a separate writable output.
        unsafe { *out = (*state).transition(event, id)? };
        Ok(())
    })
}

#[repr(C)]
pub struct ExplorerRecentAccess {
    source: ExplorerCoreString,
    last_accessed: i64,
    overlay_slot: usize,
    accepted: bool,
}

impl ExplorerRecentState {
    fn record_access(&mut self, path: String, timestamp: i64, now: i64) -> ExplorerRecentAccess {
        let accepted = !path.is_empty();
        ExplorerRecentAccess {
            source: view("finder"),
            last_accessed: if timestamp > 0 { timestamp } else { now },
            overlay_slot: if accepted { self.overlay_slot(path) } else { 0 },
            accepted,
        }
    }
}

/// # Safety
/// State is live and exclusive, path is readable and out is writable and nonoverlapping.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_recent_record_access(
    state: *mut ExplorerRecentState,
    path: ExplorerCoreString,
    timestamp: i64,
    now: i64,
    out: *mut ExplorerRecentAccess,
) -> i32 {
    status(|| {
        if state.is_null() || out.is_null() {
            return Err(INVALID);
        }
        // SAFETY: state, input and output are valid for this call.
        unsafe { *out = (*state).record_access(text(&path)?, timestamp, now) };
        Ok(())
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn obsolete_or_cancelled_loads_never_replace_the_newest_request() {
        let mut state = ExplorerRecentState::default();
        let old = state.transition(0, 0).unwrap().value;
        let newest = state.transition(0, 0).unwrap().value;
        assert!(!state.transition(2, old).unwrap().accepted);
        assert!(state.transition(5, 0).unwrap().loading);
        assert!(state.transition(1, newest).unwrap().accepted);
        assert!(!state.transition(2, newest).unwrap().accepted);
    }
    #[test]
    fn overlay_reuses_paths_and_survives_stale_completion_only() {
        let mut state = ExplorerRecentState::default();
        assert_eq!(state.overlay_slot("/a".into()), 0);
        let old = state.transition(0, 0).unwrap().value;
        assert_eq!(state.overlay_slot("/b".into()), 1);

        let active = state.transition(0, 0).unwrap().value;
        assert_eq!(state.overlay_slot("/a".into()), 1);
        assert_eq!(state.overlay_slot("/b".into()), 2);
        assert!(!state.transition(2, old).unwrap().accepted);
        assert_eq!(state.overlay_slot("/b".into()), 2);
        assert!(state.transition(2, active).unwrap().accepted);
        assert_eq!(state.overlay_slot("/b".into()), 0);
    }

    #[test]
    fn recent_access_uses_clock_only_without_a_positive_timestamp() {
        let mut state = ExplorerRecentState::default();
        state.transition(0, 0).unwrap();
        assert!(!state.record_access(String::new(), 0, 100).accepted);
        let first = state.record_access("/a".into(), 0, 100);
        assert_eq!((first.last_accessed, first.overlay_slot), (100, 1));
        let repeat = state.record_access("/a".into(), 80, 200);
        assert_eq!((repeat.last_accessed, repeat.overlay_slot), (80, 1));
    }

    #[test]
    fn saves_coalesce_to_newest_pending_generation_and_reject_duplicate_completion() {
        let mut state = ExplorerRecentState::default();
        let first = state.transition(3, 0).unwrap();
        assert!(first.dispatch);
        let skipped = state.transition(3, 0).unwrap();
        assert!(!skipped.dispatch);
        let latest = state.transition(3, 0).unwrap();
        let completion = state.transition(4, first.value).unwrap();
        assert_eq!(completion.value, latest.value);
        assert!(completion.dispatch);
        assert!(!state.transition(4, first.value).unwrap().accepted);
        assert!(state.transition(4, latest.value).unwrap().accepted);
        assert_eq!(state.transition(5, 0).unwrap().value, latest.value);
    }
    #[test]
    fn ffi_merge_keeps_winning_indices_and_filters_persisted_sources() {
        let keys = [
            ExplorerRecentKey {
                path: view("/a"),
                source: view("finder"),
                last_accessed: 7,
            },
            ExplorerRecentKey {
                path: view("/b"),
                source: view("launch"),
                last_accessed: 7,
            },
            ExplorerRecentKey {
                path: view("/a"),
                source: view("finder"),
                last_accessed: 7,
            },
        ];
        // SAFETY: keys contain live strings and selected is a separate writable output.
        unsafe {
            let mut selected = ExplorerRecentIndices {
                items: ptr::null_mut(),
                len: 0,
            };
            assert_eq!(
                explorer_recent_merge(keys.as_ptr(), keys.len(), 10, false, &mut selected),
                OK
            );
            assert_eq!(slice::from_raw_parts(selected.items, selected.len), [2, 1]);
            explorer_recent_indices_free(selected);
            selected = ExplorerRecentIndices {
                items: ptr::null_mut(),
                len: 0,
            };
            assert_eq!(
                explorer_recent_merge(keys.as_ptr(), keys.len(), 10, true, &mut selected),
                OK
            );
            assert_eq!(slice::from_raw_parts(selected.items, selected.len), [2]);
            explorer_recent_indices_free(selected);
            selected = ExplorerRecentIndices {
                items: ptr::null_mut(),
                len: 0,
            };
            assert_eq!(
                explorer_recent_merge(ptr::null(), 1, 10, false, &mut selected),
                INVALID
            );
            assert_eq!(
                explorer_recent_merge(keys.as_ptr(), keys.len(), 10, false, ptr::null_mut()),
                INVALID
            );
        }
    }

    #[test]
    fn ffi_save_persists_exact_i64_and_returns_owned_io_errors() {
        let record = RecentRecord {
            path: "/arquivo".into(),
            file_name: "arquivo".into(),
            last_accessed: i64::MAX,
            file_url: Some("file:///arquivo".into()),
            ..Default::default()
        };
        let mut input = record_view(&record);
        input.modified_iso = view("2026-11-05T10:00:00.123Z");
        let directory = tempfile::tempdir().unwrap();
        let path = directory.path().join("state/finder.json");
        let path_text = path.to_str().unwrap();
        // SAFETY: all inputs and outputs live through the synchronous calls.
        unsafe {
            let mut output = ExplorerCoreBytes {
                data: ptr::null_mut(),
                len: 0,
            };
            assert_eq!(
                explorer_recent_save(view(path_text), &input, 1, &mut output),
                OK
            );
            assert_eq!(output.len, 0);
            let json: serde_json::Value =
                serde_json::from_slice(&std::fs::read(&path).unwrap()).unwrap();
            assert_eq!(json[0]["lastAccessed"].as_i64(), Some(i64::MAX));
            assert_eq!(json[0]["filePath"], "/arquivo");
            assert_eq!(json[0]["recentSource"], "finder");

            let invalid = path.join("blocked.json");
            assert_eq!(
                explorer_recent_save(view(invalid.to_str().unwrap()), &input, 1, &mut output),
                OK
            );
            assert!(output.len > 0);
            crate::explorer_core_bytes_free(output);
        }
    }

    #[test]
    fn ffi_rejects_malformed_strings_and_null_state_outputs() {
        let malformed = [0xff];
        let key = ExplorerRecentKey {
            path: ExplorerCoreString {
                data: malformed.as_ptr(),
                len: 1,
            },
            source: view("finder"),
            last_accessed: 1,
        };
        // SAFETY: the invalid UTF-8 byte range is readable; null outputs are intentionally rejected.
        unsafe {
            let mut output = ExplorerRecentIndices {
                items: ptr::null_mut(),
                len: 0,
            };
            assert_eq!(
                explorer_recent_merge(&key, 1, 10, false, &mut output),
                INVALID
            );
            assert_eq!(
                explorer_recent_transition(ptr::null_mut(), 0, 0, ptr::null_mut()),
                INVALID
            );
            explorer_recent_indices_free(output);
        }
    }
}
