//! Search transitions and first-screen readiness.
use crate::directory_index_ffi::ExplorerDirectoryKey;

#[derive(Default)]
pub struct NavigationPresentation {
    active: bool,
    visible: bool,
    ready: bool,
    query: Vec<u16>,
    root: Vec<u16>,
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

#[cfg(test)]
mod tests {
    use super::*;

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
