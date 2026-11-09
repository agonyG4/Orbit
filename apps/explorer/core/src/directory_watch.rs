//! Policy for monitoring the folder currently shown in the Explorer.
use crate::directory_index_ffi::ExplorerDirectoryKey;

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
