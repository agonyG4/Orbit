//! Open With discovery lifetime, ordering, selection and launch feedback.
use crate::directory_index_ffi::ExplorerDirectoryKey;
use std::collections::HashMap;
use std::slice;

#[derive(Default)]
pub struct OpenWith {
    epoch: u64,
    busy: bool,
    catalog_ready: bool,
    ids: Vec<Vec<u16>>,
    selected: Vec<u16>,
    error: Vec<u16>,
}

impl OpenWith {
    fn catalog_ready(&self) -> bool {
        self.catalog_ready
    }

    fn set_catalog_ready(&mut self, ready: bool) {
        self.catalog_ready = ready;
    }

    fn begin(&mut self) -> u64 {
        self.epoch = self.epoch.wrapping_add(1);
        self.busy = true;
        self.error.clear();
        self.epoch
    }

    fn current(&self, epoch: u64) -> bool {
        self.busy && self.epoch == epoch
    }

    fn finish(&mut self, epoch: u64) -> bool {
        if !self.current(epoch) {
            return false;
        }
        self.busy = false;
        true
    }

    fn replace<'a>(&mut self, choices: impl IntoIterator<Item = (&'a [u16], bool)>) {
        self.ids.clear();
        let mut selected = &[][..];
        for (id, is_default) in choices {
            if is_default || selected.is_empty() {
                selected = id;
            }
            self.ids.push(id.to_vec());
        }
        self.selected.clear();
        self.selected.extend_from_slice(selected);
    }

    fn select(&mut self, id: &[u16]) -> bool {
        if self.selected == id || !self.ids.iter().any(|candidate| candidate == id) {
            return false;
        }
        self.selected.clear();
        self.selected.extend_from_slice(id);
        true
    }
}

struct Candidate<'a> {
    id: &'a [u16],
    sort_key: &'a [u16],
    index: usize,
}

#[repr(i32)]
enum ApplicationLookupPlan {
    Exact = 0,
    ResolveSnapshot = 1,
    NormalizedKey = 2,
}

#[repr(i32)]
enum EntryLookupPlan {
    ExplicitFile = 0,
    CatalogKey = 1,
    BuildFallback = 2,
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_open_with_application_lookup_plan(
    exact_match: bool,
    catalog_ready: bool,
) -> i32 {
    if exact_match {
        ApplicationLookupPlan::Exact as i32
    } else if catalog_ready {
        ApplicationLookupPlan::ResolveSnapshot as i32
    } else {
        ApplicationLookupPlan::NormalizedKey as i32
    }
}

fn entry_lookup_plan(explicit_file: bool, catalog_match: bool) -> i32 {
    if explicit_file {
        EntryLookupPlan::ExplicitFile as i32
    } else if catalog_match {
        EntryLookupPlan::CatalogKey as i32
    } else {
        EntryLookupPlan::BuildFallback as i32
    }
}

/// # Safety
/// The path descriptor must remain readable during this call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_open_with_entry_lookup_plan(
    path: ExplorerDirectoryKey,
    resource_file: bool,
    catalog_match: bool,
) -> i32 {
    let Ok(path) = (unsafe { path.units() }) else {
        return EntryLookupPlan::BuildFallback as i32;
    };
    let explicit_file = if path.first() == Some(&u16::from(b':')) {
        resource_file
    } else {
        std::fs::metadata(String::from_utf16_lossy(path)).is_ok_and(|metadata| metadata.is_file())
    };
    entry_lookup_plan(explicit_file, catalog_match)
}

#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Ranked {
    index: usize,
    is_default: bool,
}

struct CatalogCandidate<'a> {
    lookup_id: &'a [u16],
    catalog_index: usize,
}

fn resolve_associations(associations: &[&[u16]], catalog: &[CatalogCandidate<'_>]) -> Vec<usize> {
    let mut by_lookup_id = HashMap::with_capacity(catalog.len());
    for entry in catalog {
        by_lookup_id.entry(entry.lookup_id).or_insert(entry);
    }
    let mut candidates = Vec::new();
    for id in associations {
        if let Some(entry) = by_lookup_id.get(*id) {
            candidates.push(entry.catalog_index);
        }
    }
    candidates
}

fn order<'a>(
    choices: &'a mut [Candidate<'a>],
    default: &'a [u16],
) -> impl Iterator<Item = Ranked> + 'a {
    choices.sort_by(|left, right| {
        left.sort_key
            .cmp(right.sort_key)
            .then_with(|| left.id.cmp(right.id))
    });
    choices.iter().map(move |choice| Ranked {
        index: choice.index,
        is_default: choice.id == default,
    })
}

#[repr(C)]
pub struct Choice {
    id: ExplorerDirectoryKey,
    sort_key: ExplorerDirectoryKey,
    is_default: bool,
}

#[repr(C)]
pub struct CatalogChoice {
    lookup_id: ExplorerDirectoryKey,
}

#[repr(C)]
pub struct OpenWithView {
    selected: ExplorerDirectoryKey,
    error: ExplorerDirectoryKey,
    busy: bool,
}

fn view(value: &[u16]) -> ExplorerDirectoryKey {
    ExplorerDirectoryKey {
        data: value.as_ptr(),
        len: value.len(),
    }
}

unsafe fn inputs<'a>(choices: *const Choice, len: usize) -> Option<&'a [Choice]> {
    if len == 0 {
        Some(&[])
    } else if choices.is_null() || len > isize::MAX as usize / size_of::<Choice>() {
        None
    } else {
        Some(unsafe { slice::from_raw_parts(choices, len) })
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_open_with_new() -> *mut OpenWith {
    Box::into_raw(Box::new(OpenWith::default()))
}

/// # Safety
/// A live owned allocation, consumed once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_open_with_free(state: *mut OpenWith) {
    drop(unsafe { Box::from_raw(state) });
}

/// # Safety
/// Live readable state; view strings borrow until the next mutation.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_open_with_view(state: *const OpenWith) -> OpenWithView {
    let state = unsafe { &*state };
    OpenWithView {
        selected: view(&state.selected),
        error: view(&state.error),
        busy: state.busy,
    }
}

/// # Safety
/// State must be live and exclusive.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_open_with_begin(state: *mut OpenWith) -> u64 {
    unsafe { &mut *state }.begin()
}

/// # Safety
/// State must be live and readable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_open_with_current(state: *const OpenWith, epoch: u64) -> bool {
    unsafe { &*state }.current(epoch)
}

/// # Safety
/// State must be live and exclusive.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_open_with_finish(state: *mut OpenWith, epoch: u64) -> bool {
    unsafe { &mut *state }.finish(epoch)
}

/// # Safety
/// State must be live and readable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_open_with_catalog_ready(state: *const OpenWith) -> bool {
    unsafe { &*state }.catalog_ready()
}

/// # Safety
/// State must be live and exclusive.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_open_with_set_catalog_ready(state: *mut OpenWith, ready: bool) {
    unsafe { &mut *state }.set_catalog_ready(ready);
}

/// # Safety
/// State must be live and exclusive. Descriptors and their ranges must be readable and separate from state.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_open_with_replace(
    state: *mut OpenWith,
    choices: *const Choice,
    len: usize,
) -> bool {
    let Some(choices) = (unsafe { inputs(choices, len) }) else {
        return false;
    };
    let Some(ids): Option<Vec<_>> = choices
        .iter()
        .map(|choice| {
            unsafe { choice.id.units() }
                .ok()
                .map(|id| (id, choice.is_default))
        })
        .collect()
    else {
        return false;
    };
    unsafe { &mut *state }.replace(ids);
    true
}

/// # Safety
/// State must be live and exclusive. ID must be readable and separate from state.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_open_with_select(
    state: *mut OpenWith,
    id: ExplorerDirectoryKey,
) -> bool {
    unsafe { id.units() }.is_ok_and(|id| unsafe { &mut *state }.select(id))
}

/// # Safety
/// State must be live and exclusive.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_open_with_prepare_launch(
    state: *mut OpenWith,
    has_desktop_file: bool,
    has_service: bool,
) -> bool {
    if has_desktop_file && has_service {
        return true;
    }
    unsafe { &mut *state }.error = "application_not_selected".encode_utf16().collect();
    false
}

/// # Safety
/// State must be live and exclusive. Error must be readable and separate from state.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_open_with_launch_error(
    state: *mut OpenWith,
    error: ExplorerDirectoryKey,
) {
    if let Ok(error) = unsafe { error.units() } {
        let state = unsafe { &mut *state };
        state.error.clear();
        state.error.extend_from_slice(error);
    }
}

/// # Safety
/// Inputs must be readable, and output must be a separate writable array of len items.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_open_with_order(
    choices: *const Choice,
    len: usize,
    default: ExplorerDirectoryKey,
    output: *mut Ranked,
) -> bool {
    if len == 0 {
        return true;
    }
    if output.is_null() || len > isize::MAX as usize / size_of::<Ranked>() {
        return false;
    }
    let (Some(choices), Ok(default)) =
        (unsafe { inputs(choices, len) }, unsafe { default.units() })
    else {
        return false;
    };
    let Some(mut candidates): Option<Vec<_>> = choices
        .iter()
        .enumerate()
        .map(|(index, choice)| {
            Some(Candidate {
                index,
                id: unsafe { choice.id.units() }.ok()?,
                sort_key: unsafe { choice.sort_key.units() }.ok()?,
            })
        })
        .collect()
    else {
        return false;
    };
    for (index, ranked) in order(&mut candidates, default).enumerate() {
        unsafe { output.add(index).write(ranked) };
    }
    true
}

/// # Safety
/// Inputs must be readable and output must hold at least `association_len` items.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_open_with_discover(
    associations: *const ExplorerDirectoryKey,
    association_len: usize,
    catalog: *const CatalogChoice,
    catalog_len: usize,
    output: *mut usize,
    output_len: *mut usize,
) -> bool {
    if output_len.is_null()
        || association_len > isize::MAX as usize / size_of::<usize>()
        || (association_len > 0 && output.is_null())
    {
        return false;
    }
    let (Some(associations), Some(catalog)) = (
        unsafe { directory_keys(associations, association_len) },
        unsafe { catalog_inputs(catalog, catalog_len) },
    ) else {
        return false;
    };
    let Some(associations): Option<Vec<_>> = associations
        .iter()
        .map(|key| unsafe { key.units() }.ok())
        .collect()
    else {
        return false;
    };
    let Some(catalog): Option<Vec<_>> = catalog
        .iter()
        .enumerate()
        .map(|(catalog_index, entry)| {
            Some(CatalogCandidate {
                lookup_id: unsafe { entry.lookup_id.units() }.ok()?,
                catalog_index,
            })
        })
        .collect()
    else {
        return false;
    };
    let selected = resolve_associations(&associations, &catalog);
    for (index, catalog_index) in selected.iter().enumerate() {
        unsafe { output.add(index).write(*catalog_index) };
    }
    unsafe { output_len.write(selected.len()) };
    true
}

unsafe fn directory_keys<'a>(
    keys: *const ExplorerDirectoryKey,
    len: usize,
) -> Option<&'a [ExplorerDirectoryKey]> {
    if len == 0 {
        Some(&[])
    } else if keys.is_null() || len > isize::MAX as usize / size_of::<ExplorerDirectoryKey>() {
        None
    } else {
        Some(unsafe { slice::from_raw_parts(keys, len) })
    }
}

unsafe fn catalog_inputs<'a>(
    entries: *const CatalogChoice,
    len: usize,
) -> Option<&'a [CatalogChoice]> {
    if len == 0 {
        Some(&[])
    } else if entries.is_null() || len > isize::MAX as usize / size_of::<CatalogChoice>() {
        None
    } else {
        Some(unsafe { slice::from_raw_parts(entries, len) })
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn lookup_plans_preserve_catalog_and_path_precedence() {
        assert_eq!(explorer_open_with_application_lookup_plan(true, false), 0);
        assert_eq!(explorer_open_with_application_lookup_plan(false, true), 1);
        assert_eq!(explorer_open_with_application_lookup_plan(false, false), 2);
        assert_eq!(entry_lookup_plan(true, true), 0);
        assert_eq!(entry_lookup_plan(false, true), 1);
        assert_eq!(entry_lookup_plan(false, false), 2);
    }

    #[test]
    fn only_the_current_discovery_can_finish() {
        let mut state = OpenWith::default();
        let first = state.begin();
        let second = state.begin();
        assert!(!state.finish(first));
        assert!(state.busy);
        assert!(state.finish(second));
        assert!(!state.busy);
        assert!(!state.finish(second));
    }

    #[test]
    fn selection_prefers_default_and_rejects_unknown_or_unchanged_ids() {
        let mut state = OpenWith::default();
        state.replace([(&[1][..], false), (&[2][..], true), (&[3][..], false)]);
        assert_eq!(state.selected, [2]);
        assert!(!state.select(&[2]));
        assert!(!state.select(&[4]));
        assert!(state.select(&[1]));
        state.replace([(&[3][..], false)]);
        assert_eq!(state.selected, [3]);
    }

    #[test]
    fn sorting_uses_folded_names_then_exact_desktop_id() {
        let mut choices = [
            choice(&[3], &[1], 0),
            choice(&[2], &[2], 1),
            choice(&[1], &[1], 2),
        ];
        let ordered: Vec<_> = order(&mut choices, &[2])
            .map(|item| (item.index, item.is_default))
            .collect();
        assert_eq!(ordered, [(2, false), (0, false), (1, true)]);
    }

    #[test]
    fn association_merge_skips_missing_ids_and_preserves_duplicates_in_input_order() {
        let catalog = [
            CatalogCandidate {
                lookup_id: &[b'b' as u16],
                catalog_index: 0,
            },
            CatalogCandidate {
                lookup_id: &[b'a' as u16],
                catalog_index: 1,
            },
        ];
        let associations = [
            &[b'b' as u16][..],
            &[b'm' as u16],
            &[b'a' as u16],
            &[b'b' as u16],
        ];
        let result = resolve_associations(&associations, &catalog);
        assert_eq!(result, [0, 1, 0]);
    }

    fn choice<'a>(id: &'a [u16], sort_key: &'a [u16], index: usize) -> Candidate<'a> {
        Candidate {
            id,
            sort_key,
            index,
        }
    }
}
