//! Policy for monitoring the folder currently shown in the Explorer.
use crate::directory_index_ffi::ExplorerDirectoryKey;

#[derive(Default)]
pub struct DirectoryWatch {
    path: Vec<u16>,
}

impl DirectoryWatch {
    fn set(&mut self, path: &[u16]) {
        self.path = path.to_vec();
    }
    fn clear(&mut self) -> bool {
        if self.path.is_empty() {
            return false;
        }
        self.path.clear();
        true
    }
    fn unchanged(&self, path: &[u16], registered: bool) -> bool {
        registered && matches_watch(&self.path, path)
    }
    fn delay(&self, path: &[u16]) -> i32 {
        if matches_watch(&self.path, path) {
            260
        } else {
            0
        }
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_directory_watch_new() -> *mut DirectoryWatch {
    Box::into_raw(Box::new(DirectoryWatch::default()))
}

/// # Safety
/// State is null or a live allocation consumed exactly once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_directory_watch_free(state: *mut DirectoryWatch) {
    if !state.is_null() {
        drop(unsafe { Box::from_raw(state) });
    }
}

/// # Safety
/// State is live; the returned path borrows it until mutation or free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_directory_watch_path(
    state: &DirectoryWatch,
) -> ExplorerDirectoryKey {
    ExplorerDirectoryKey {
        data: state.path.as_ptr(),
        len: state.path.len(),
    }
}

/// # Safety
/// State is live and exclusive; path references readable UTF-16 for this call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_directory_watch_set(
    state: &mut DirectoryWatch,
    path: ExplorerDirectoryKey,
) -> bool {
    let Ok(path) = (unsafe { path.units() }) else {
        return false;
    };
    state.set(path);
    true
}

/// # Safety
/// State is live and exclusively accessed.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_directory_watch_clear(state: &mut DirectoryWatch) -> bool {
    state.clear()
}

/// # Safety
/// State is live, and requested references readable UTF-16.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_directory_watch_state_unchanged(
    state: &DirectoryWatch,
    requested: ExplorerDirectoryKey,
    registered: bool,
) -> bool {
    unsafe { requested.units() }.is_ok_and(|path| state.unchanged(path, registered))
}

/// # Safety
/// State is live, and changed references readable UTF-16.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_directory_watch_state_delay(
    state: &DirectoryWatch,
    changed: ExplorerDirectoryKey,
) -> i32 {
    unsafe { changed.units() }.map_or(0, |path| state.delay(path))
}

fn matches_watch(watched: &[u16], path: &[u16]) -> bool {
    !watched.is_empty() && watched == path
}

/// # Safety
/// Both path keys must be readable for the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_directory_watch_unchanged(
    watched: ExplorerDirectoryKey,
    requested: ExplorerDirectoryKey,
    registered: bool,
) -> bool {
    registered
        && unsafe {
            watched
                .units()
                .and_then(|watched| requested.units().map(|requested| (watched, requested)))
        }
        .is_ok_and(|(watched, requested)| matches_watch(watched, requested))
}

/// # Safety
/// Both path keys must be readable for the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_directory_watch_delay(
    watched: ExplorerDirectoryKey,
    changed: ExplorerDirectoryKey,
) -> i32 {
    match unsafe {
        watched
            .units()
            .and_then(|watched| changed.units().map(|changed| (watched, changed)))
    } {
        Ok((watched, changed)) if matches_watch(watched, changed) => 260,
        _ => 0,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn watch_owns_exact_path_and_ignores_stale_events() {
        let mut state = DirectoryWatch::default();
        let first = [47, 65, 0xd800];
        let second = [47, 66];
        assert!(!state.clear());
        state.set(&first);
        assert!(state.unchanged(&first, true));
        assert!(!state.unchanged(&first, false));
        assert_eq!(state.delay(&first), 260);
        state.set(&second);
        assert_eq!(state.delay(&first), 0);
        assert_eq!(state.delay(&second), 260);
        assert!(state.clear());
        assert!(!state.clear());
        assert_eq!(state.delay(&second), 0);
    }
}
