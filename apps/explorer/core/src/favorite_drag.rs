//! Transaction state for sidebar favorite reordering.
use crate::directory_index_ffi::ExplorerDirectoryKey;

pub type FavoritePathAt = Option<
    unsafe extern "C" fn(
        context: *mut std::ffi::c_void,
        row: isize,
        out_path: *mut ExplorerDirectoryKey,
    ) -> bool,
>;

#[derive(Default)]
pub struct FavoriteDrag {
    path: Option<Vec<u16>>,
}

pub(crate) fn normalize_path(path: &[u16]) -> Vec<u16> {
    const SLASH: u16 = b'/' as u16;
    const DOT: u16 = b'.' as u16;
    if path.first() != Some(&SLASH) {
        return path.to_vec();
    }
    let mut parts: Vec<&[u16]> = Vec::new();
    for part in path.split(|unit| *unit == SLASH) {
        match part {
            [] | [DOT] => {}
            [DOT, DOT] if parts.last().is_some_and(|last| *last != [DOT, DOT]) => {
                parts.pop();
            }
            _ => parts.push(part),
        }
    }
    let mut result = vec![SLASH];
    for (index, part) in parts.into_iter().enumerate() {
        if index != 0 {
            result.push(SLASH);
        }
        result.extend_from_slice(part);
    }
    result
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
/// `path_at` must synchronously return a readable UTF-16 key whose storage remains
/// valid until the next callback. The context and path must remain live for the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_favorite_index_of_path(
    path: ExplorerDirectoryKey,
    count: isize,
    path_at: FavoritePathAt,
    context: *mut std::ffi::c_void,
) -> isize {
    if count <= 0 {
        return -1;
    }
    let Some(path_at) = path_at else { return -1 };
    let Ok(path) = (unsafe { path.units() }) else {
        return -1;
    };
    let path = normalize_path(path);
    let mut candidate = ExplorerDirectoryKey {
        data: std::ptr::null(),
        len: 0,
    };
    for row in 0..count {
        // SAFETY: callback and context satisfy the synchronous contract above.
        if !unsafe { path_at(context, row, &mut candidate) } {
            continue;
        }
        // SAFETY: callback returns a valid key for the duration of this iteration.
        if unsafe { candidate.units() }.is_ok_and(|units| normalize_path(units) == path) {
            return row;
        }
    }
    -1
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
    state.path = Some(normalize_path(path));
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
            .is_none_or(|path| state.path.as_ref() != Some(&normalize_path(path)))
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
