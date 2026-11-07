//! Transaction state for sidebar favorite reordering.
use crate::directory_index_ffi::ExplorerDirectoryKey;

#[derive(Default)]
pub struct FavoriteDrag {
    path: Option<Vec<u16>>,
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_favorite_drag_new() -> *mut FavoriteDrag {
    Box::into_raw(Box::new(FavoriteDrag::default()))
}

/// # Safety
/// State must be a live owned allocation, consumed once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_favorite_drag_free(state: *mut FavoriteDrag) {
    drop(unsafe { Box::from_raw(state) });
}

/// # Safety
/// State must be live and readable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_favorite_drag_active(state: *const FavoriteDrag) -> bool {
    unsafe { &*state }.path.is_some()
}

/// # Safety
/// State must be live and exclusive; path must be readable and not alias state.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_favorite_drag_begin(
    state: *mut FavoriteDrag,
    path: ExplorerDirectoryKey,
    row: isize,
) -> bool {
    let state = unsafe { &mut *state };
    if state.path.is_some() || row < 0 {
        return false;
    }
    let Ok(path) = (unsafe { path.units() }) else {
        return false;
    };
    state.path = Some(path.to_vec());
    true
}

/// # Safety
/// State must be live and readable; path must be readable during the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_favorite_drag_target(
    state: *const FavoriteDrag,
    path: ExplorerDirectoryKey,
    from: isize,
    target: isize,
    count: isize,
) -> isize {
    let state = unsafe { &*state };
    if from < 0
        || from >= count
        || count <= 0
        || unsafe { path.units() }
            .ok()
            .is_none_or(|path| state.path.as_deref() != Some(path))
    {
        return -1;
    }
    let target = target.clamp(0, count - 1);
    if from == target { -1 } else { target }
}

/// # Safety
/// State must be live and exclusive.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_favorite_drag_end(state: *mut FavoriteDrag) -> bool {
    unsafe { &mut *state }.path.take().is_some()
}
