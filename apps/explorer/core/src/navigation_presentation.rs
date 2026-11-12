//! Search transitions and first-screen readiness.
use crate::directory_index_ffi::ExplorerDirectoryKey;

#[derive(Default)]
pub struct NavigationPresentation {
    active: bool,
    visible: bool,
    ready: bool,
    remote: bool,
    query: Vec<u16>,
    root: Vec<u16>,
    listing: ListingOptions,
    loading: bool,
    load_error: Vec<u16>,
}

struct ListingOptions {
    sort_field: Vec<u16>,
    show_hidden: bool,
    sort_ascending: bool,
    folders_first: bool,
    previews: bool,
}

impl Default for ListingOptions {
    fn default() -> Self {
        Self {
            sort_field: "name".encode_utf16().collect(),
            show_hidden: false,
            sort_ascending: true,
            folders_first: true,
            previews: true,
        }
    }
}

/// # Safety
/// State must be a live NavigationPresentation.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_loading(state: *const NavigationPresentation) -> bool {
    unsafe { &*state }.loading
}

/// # Safety
/// State must be live and exclusive.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_set_loading(
    state: *mut NavigationPresentation,
    loading: bool,
) -> bool {
    std::mem::replace(&mut unsafe { &mut *state }.loading, loading) != loading
}

/// # Safety
/// State must be a live NavigationPresentation. Returned UTF-16 borrows until mutation or free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_load_error(
    state: *const NavigationPresentation,
) -> ExplorerDirectoryKey {
    view(&unsafe { &*state }.load_error)
}

/// # Safety
/// State must be live and exclusive. Input must be readable and separate from state.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_set_load_error(
    state: *mut NavigationPresentation,
    error: ExplorerDirectoryKey,
) -> bool {
    let Ok(error) = (unsafe { error.units() }) else {
        return false;
    };
    let state = unsafe { &mut *state };
    if state.load_error == error {
        return false;
    }
    state.load_error.clear();
    state.load_error.extend_from_slice(error);
    true
}

#[repr(C)]
pub struct ListingOptionsView {
    sort_field: ExplorerDirectoryKey,
    show_hidden: bool,
    sort_ascending: bool,
    folders_first: bool,
    previews: bool,
}

/// # Safety
/// State is live; the sort field borrows until state is mutated or freed.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_listing_options(
    state: &NavigationPresentation,
) -> ListingOptionsView {
    let options = &state.listing;
    ListingOptionsView {
        sort_field: view(&options.sort_field),
        show_hidden: options.show_hidden,
        sort_ascending: options.sort_ascending,
        folders_first: options.folders_first,
        previews: options.previews,
    }
}

/// # Safety
/// State is exclusive. The sort field must be readable and separate from state.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_listing_option_set(
    state: &mut NavigationPresentation,
    option: u8,
    enabled: bool,
    sort_field: ExplorerDirectoryKey,
) -> bool {
    let options = &mut state.listing;
    let flag = match option {
        0 => &mut options.show_hidden,
        1 => &mut options.sort_ascending,
        2 => &mut options.folders_first,
        3 => &mut options.previews,
        4 => {
            let Ok(field) = (unsafe { sort_field.units() }) else {
                return false;
            };
            if options.sort_field == field {
                return false;
            }
            options.sort_field.clear();
            options.sort_field.extend_from_slice(field);
            return true;
        }
        _ => return false,
    };
    std::mem::replace(flag, enabled) != enabled
}

impl NavigationPresentation {
    fn clear(&mut self) -> u8 {
        let changed = self.active || !self.query.is_empty() || !self.root.is_empty();
        self.active = false;
        self.visible = false;
        self.query.clear();
        self.root.clear();
        u8::from(changed)
    }

    fn apply(&mut self, operation: u8, root: &[u16], query: &[u16]) -> u8 {
        match operation {
            1 if self.query != query => {
                self.query = query.to_vec();
                1
            }
            2 if !self.visible => {
                self.visible = true;
                1
            }
            3 => {
                self.visible = true;
                self.active = true;
                self.root = root.to_vec();
                self.query = query.to_vec();
                1
            }
            4 => self.clear(),
            5 if self.visible || self.active => 1 + self.clear(),
            _ => 0,
        }
    }
}

fn view(value: &[u16]) -> ExplorerDirectoryKey {
    ExplorerDirectoryKey {
        data: value.as_ptr(),
        len: value.len(),
    }
}

#[repr(C)]
pub struct PresentationView {
    query: ExplorerDirectoryKey,
    root: ExplorerDirectoryKey,
    active: bool,
    visible: bool,
    ready: bool,
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_nav_presentation_new() -> *mut NavigationPresentation {
    Box::into_raw(Box::new(NavigationPresentation::default()))
}

/// # Safety
/// State must be live and owned, and consumed once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_presentation_free(state: *mut NavigationPresentation) {
    drop(unsafe { Box::from_raw(state) });
}

/// # Safety
/// State must be live. Returned strings borrow until mutation or free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_presentation_view(
    state: *const NavigationPresentation,
) -> PresentationView {
    let state = unsafe { &*state };
    PresentationView {
        query: view(&state.query),
        root: view(&state.root),
        active: state.active,
        visible: state.visible,
        ready: state.ready,
    }
}

/// # Safety
/// State must be live and exclusive. Inputs must be readable and separate from state.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_search_apply(
    state: *mut NavigationPresentation,
    operation: u8,
    root: ExplorerDirectoryKey,
    query: ExplorerDirectoryKey,
) -> u8 {
    let (Ok(root), Ok(query)) = (unsafe { root.units() }, unsafe { query.units() }) else {
        return 0;
    };
    unsafe { &mut *state }.apply(operation, root, query)
}

/// # Safety
/// State must be live and exclusive.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_set_ready(
    state: *mut NavigationPresentation,
    ready: bool,
) -> bool {
    std::mem::replace(&mut unsafe { &mut *state }.ready, ready) != ready
}

#[unsafe(no_mangle)]
/// # Safety
/// State must be a live `NavigationPresentation`.
pub unsafe extern "C" fn explorer_nav_remote_state(state: *const NavigationPresentation) -> bool {
    unsafe { &*state }.remote
}

/// # Safety
/// State must be live and exclusive.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_remote_set(
    state: *mut NavigationPresentation,
    remote: bool,
) -> bool {
    std::mem::replace(&mut unsafe { &mut *state }.remote, remote) != remote
}

#[repr(C)]
pub struct ListingPlan {
    readiness: u8,
    recent: bool,
}

/// # Safety
/// Path must refer to readable UTF-16 code units for the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_listing_plan(
    path: ExplorerDirectoryKey,
    cached: bool,
    refreshing: bool,
    has_rows: bool,
    searching: bool,
) -> ListingPlan {
    let readiness = if cached {
        2
    } else if refreshing && has_rows && !searching {
        1
    } else {
        0
    };
    let recent = unsafe { path.units() }
        .is_ok_and(|path| path.iter().copied().eq("recent://".encode_utf16()));
    ListingPlan { readiness, recent }
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_nav_first_screen_rows(ready: bool, rows: i32) -> i32 {
    if ready { 0 } else { rows.clamp(0, 64) }
}

#[repr(C)]
pub struct SearchPlan {
    root: ExplorerDirectoryKey,
    query: ExplorerDirectoryKey,
    action: u8,
}

fn trimmed(mut text: &[u16]) -> &[u16] {
    let space = |unit: u16| char::from_u32(u32::from(unit)).is_some_and(char::is_whitespace);
    while text.first().is_some_and(|&unit| space(unit)) {
        text = &text[1..];
    }
    while text.last().is_some_and(|&unit| space(unit)) {
        text = &text[..text.len() - 1];
    }
    text
}

/// # Safety
/// Inputs must be readable UTF-16; returned views borrow the inputs.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_search_plan(
    current: ExplorerDirectoryKey,
    root: ExplorerDirectoryKey,
    query: ExplorerDirectoryKey,
) -> SearchPlan {
    let current = unsafe { current.units() }.unwrap_or_default();
    let root = unsafe { root.units() }.unwrap_or_default();
    let query = unsafe { query.units() }.unwrap_or_default();
    let (root, query) = if query.is_empty() {
        (current, root)
    } else if root.is_empty() {
        (current, query)
    } else {
        (root, query)
    };
    let query = trimmed(query);
    let action = if query.is_empty() {
        1
    } else if root.is_empty() {
        0
    } else {
        2
    };
    SearchPlan {
        root: view(root),
        query: view(query),
        action,
    }
}

#[repr(C)]
pub struct RefreshPlan {
    path: ExplorerDirectoryKey,
    query: ExplorerDirectoryKey,
    action: u8,
}

/// # Safety
/// State must be live and both path inputs readable. Views borrow these inputs.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_refresh_plan(
    state: *const NavigationPresentation,
    current: ExplorerDirectoryKey,
    changed: ExplorerDirectoryKey,
    from_watcher: bool,
    remote: bool,
) -> RefreshPlan {
    let state = unsafe { &*state };
    let current = unsafe { current.units() }.unwrap_or_default();
    if current.is_empty()
        || (from_watcher
            && (remote || state.active || unsafe { changed.units() }.ok() != Some(current)))
    {
        RefreshPlan {
            path: view(&[]),
            query: view(&[]),
            action: 0,
        }
    } else if state.active {
        RefreshPlan {
            path: view(&state.root),
            query: view(&state.query),
            action: 2,
        }
    } else {
        RefreshPlan {
            path: view(current),
            query: view(&[]),
            action: 1,
        }
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_nav_cover_candidate(
    empty: bool,
    current: bool,
    cacheable: bool,
    cached: bool,
) -> bool {
    !empty && !current && cacheable && !cached
}

/// # Safety
/// The path is readable, and the optional callback must not retain it or unwind.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_directory_exists(
    path: ExplorerDirectoryKey,
    resource_directory: Option<
        unsafe extern "C" fn(*mut std::ffi::c_void, ExplorerDirectoryKey) -> bool,
    >,
    context: *mut std::ffi::c_void,
) -> bool {
    let Ok(units) = (unsafe { path.units() }) else {
        return false;
    };
    if units.first() == Some(&u16::from(b':')) {
        return resource_directory.is_some_and(|callback| unsafe { callback(context, path) });
    }
    let name = String::from_utf16_lossy(units);
    std::fs::metadata(if name.is_empty() { "." } else { &name })
        .is_ok_and(|metadata| metadata.is_dir())
}

/// An immutable breadcrumb projection. Each label and target is a slice of
/// the same owned path, so deep paths do not duplicate every prefix.
pub struct NavigationBreadcrumbs {
    path: Vec<u16>,
    labels: Vec<std::ops::Range<usize>>,
}

impl NavigationBreadcrumbs {
    fn new(path: &[u16], opaque: bool) -> Self {
        const SLASH: u16 = b'/' as u16;
        if path.is_empty() {
            return Self {
                path: Vec::new(),
                labels: Vec::new(),
            };
        }
        if opaque || path == [SLASH] {
            return Self {
                path: path.to_vec(),
                labels: std::iter::once(0..path.len()).collect(),
            };
        }
        let mut joined = Vec::with_capacity(path.len().saturating_add(1));
        let mut labels = Vec::new();
        for part in path
            .split(|&unit| unit == SLASH)
            .filter(|part| !part.is_empty())
        {
            joined.push(SLASH);
            let start = joined.len();
            joined.extend_from_slice(part);
            labels.push(start..joined.len());
        }
        Self {
            path: joined,
            labels,
        }
    }
}

#[repr(C)]
pub struct BreadcrumbView {
    label: ExplorerDirectoryKey,
    path: ExplorerDirectoryKey,
}

/// # Safety
/// Path must be readable native UTF-16 during this call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_breadcrumbs_new(
    path: ExplorerDirectoryKey,
    opaque: bool,
) -> *mut NavigationBreadcrumbs {
    crate::backend_protocol::owned(
        unsafe { path.units() }
            .ok()
            .map(|path| NavigationBreadcrumbs::new(path, opaque)),
    )
}

/// # Safety
/// Consume a live breadcrumb plan exactly once, or pass null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_breadcrumbs_free(plan: *mut NavigationBreadcrumbs) {
    if !plan.is_null() {
        drop(unsafe { Box::from_raw(plan) });
    }
}

/// # Safety
/// Plan must be live.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_breadcrumbs_count(plan: &NavigationBreadcrumbs) -> usize {
    plan.labels.len()
}

/// # Safety
/// Plan must be live. Both keys borrow the plan until it is freed.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_nav_breadcrumbs_part(
    plan: &NavigationBreadcrumbs,
    index: usize,
) -> BreadcrumbView {
    plan.labels.get(index).map_or(
        BreadcrumbView {
            label: view(&[]),
            path: view(&[]),
        },
        |range| BreadcrumbView {
            label: view(&plan.path[range.clone()]),
            path: view(&plan.path[..range.end]),
        },
    )
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn loading_and_load_error_state_report_only_real_transitions_and_preserve_utf16() {
        let mut state = NavigationPresentation::default();
        // SAFETY: state is live; all borrowed input/output is used within this scope.
        unsafe {
            assert!(!explorer_nav_loading(&state));
            assert!(!explorer_nav_set_loading(&mut state, false));
            assert!(explorer_nav_set_loading(&mut state, true));
            assert!(explorer_nav_loading(&state));
            assert!(!explorer_nav_set_loading(&mut state, true));

            let error = [0x0065, 0xd800, 0x0072];
            assert!(explorer_nav_set_load_error(&mut state, view(&error)));
            assert_eq!(explorer_nav_load_error(&state).units().unwrap(), error);
            assert!(!explorer_nav_set_load_error(&mut state, view(&error)));
            assert!(explorer_nav_set_load_error(&mut state, view(&[])));
            assert!(explorer_nav_load_error(&state).units().unwrap().is_empty());
        }
    }

    #[test]
    fn listing_options_report_changes_only_after_the_new_state_is_visible() {
        let mut state = NavigationPresentation::default();
        // SAFETY: live exclusive state and an empty input descriptor.
        unsafe {
            let defaults = explorer_nav_listing_options(&state);
            assert!(!defaults.show_hidden);
            assert!(defaults.previews);
            assert!(!explorer_nav_listing_option_set(
                &mut state,
                0,
                false,
                view(&[])
            ));
            assert!(explorer_nav_listing_option_set(
                &mut state,
                0,
                true,
                view(&[])
            ));
            assert!(explorer_nav_listing_options(&state).show_hidden);
            assert!(!explorer_nav_listing_option_set(
                &mut state,
                0,
                true,
                view(&[])
            ));
        }
    }

    #[test]
    fn remote_state_is_authoritative_and_reports_transitions() {
        let mut state = NavigationPresentation::default();
        // SAFETY: state is live and exclusive for each operation.
        unsafe {
            assert!(!explorer_nav_remote_state(&state));
            assert!(explorer_nav_remote_set(&mut state, true));
            assert!(explorer_nav_remote_state(&state));
            assert!(!explorer_nav_remote_set(&mut state, true));
            assert!(explorer_nav_remote_set(&mut state, false));
            assert!(!explorer_nav_remote_state(&state));
        }
    }

    #[test]
    fn breadcrumb_targets_keep_path_components_and_opaque_locations_distinct() {
        let path: Vec<_> = "//home///Área/".encode_utf16().collect();
        let plan = NavigationBreadcrumbs::new(&path, false);
        assert_eq!(plan.path, "/home/Área".encode_utf16().collect::<Vec<_>>());
        assert_eq!(plan.labels, vec![1..5, 6..10]);

        let path: Vec<_> = "smb://host/share".encode_utf16().collect();
        let plan = NavigationBreadcrumbs::new(&path, true);
        assert_eq!(plan.path, path);
        assert_eq!(plan.labels.len(), 1);
        assert_eq!(plan.labels[0], 0..path.len());
    }

    #[test]
    fn watcher_refreshes_only_the_current_local_listing_and_manual_refresh_repeats_search() {
        let current = [1, 2];
        let different = [1, 3];
        let mut state = NavigationPresentation::default();
        let plan = |state: &NavigationPresentation, changed: &[u16], watcher, remote| unsafe {
            explorer_nav_refresh_plan(state, view(&current), view(changed), watcher, remote)
        };
        assert_eq!(plan(&state, &different, true, false).action, 0);
        assert_eq!(plan(&state, &current, true, true).action, 0);
        assert_eq!(plan(&state, &current, true, false).action, 1);
        state.apply(3, &different, &[4]);
        assert_eq!(plan(&state, &current, true, false).action, 0);
        let manual = plan(&state, &[], false, true);
        assert_eq!(manual.action, 2);
        assert_eq!(unsafe { manual.path.units() }.unwrap(), &different);
        assert_eq!(unsafe { manual.query.units() }.unwrap(), &[4]);
    }

    #[test]
    fn listing_refresh_keeps_rows_only_for_a_populated_non_search_view() {
        let path: Vec<_> = "recent://".encode_utf16().collect();
        let plan = |cached, has_rows, searching| unsafe {
            explorer_nav_listing_plan(view(&path), cached, true, has_rows, searching)
        };
        assert_eq!(plan(false, false, false).readiness, 0);
        assert_eq!(plan(false, true, true).readiness, 0);
        assert_eq!(plan(false, true, false).readiness, 1);
        assert_eq!(plan(true, true, true).readiness, 2);
        assert!(plan(true, true, true).recent);
    }

    #[test]
    fn hiding_search_clears_active_state_and_reports_legacy_notifications() {
        let mut state = NavigationPresentation::default();
        assert_eq!(state.apply(2, &[], &[]), 1);
        assert_eq!(state.apply(2, &[], &[]), 0);
        assert_eq!(state.apply(3, &[1], &[2]), 1);
        assert_eq!(state.apply(5, &[], &[]), 2);
        assert!(!state.visible && !state.active && state.query.is_empty() && state.root.is_empty());
        assert_eq!(state.apply(5, &[], &[]), 0);
    }
}
