//! C interface for listing cache slots; Qt retains ownership of the listing payloads.
#![deny(unsafe_op_in_unsafe_fn)]
use crate::directory_cache::{ExplorerListingCache, ExplorerListingChange, ExplorerListingKey};
use crate::directory_index_ffi::ExplorerDirectoryKey;
use std::ptr;

#[unsafe(no_mangle)]
pub extern "C" fn explorer_listing_cache_new() -> *mut ExplorerListingCache {
    Box::into_raw(Box::new(ExplorerListingCache::default()))
}

/// # Safety
/// Null or a live cache returned by the constructor, consumed once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_listing_cache_free(cache: *mut ExplorerListingCache) {
    if !cache.is_null() {
        drop(unsafe { Box::from_raw(cache) });
    }
}

/// # Safety
/// Both descriptors must reference readable, aligned UTF-16 until this call returns.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_listing_key_new(
    path: ExplorerDirectoryKey,
    sort_field: ExplorerDirectoryKey,
    remote: bool,
    show_hidden: bool,
    ascending: bool,
    folders_first: bool,
    previews: bool,
) -> *mut ExplorerListingKey {
    if remote {
        return ptr::null_mut();
    }
    let (Ok(path), Ok(sort_field)) = (unsafe { path.units() }, unsafe { sort_field.units() })
    else {
        return ptr::null_mut();
    };
    if !crate::runtime_paths::is_qt_absolute_path(path) {
        return ptr::null_mut();
    }
    Box::into_raw(Box::new(ExplorerListingKey {
        path: path.to_vec(),
        sort_field: sort_field.to_vec(),
        show_hidden,
        ascending,
        folders_first,
        previews,
    }))
}

/// # Safety
/// Null or a live key returned by the constructor, consumed once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_listing_key_free(key: *mut ExplorerListingKey) {
    if !key.is_null() {
        drop(unsafe { Box::from_raw(key) });
    }
}

/// # Safety
/// Cache must be live and exclusively accessible; key must be live or null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_listing_set_displayed(
    cache: *mut ExplorerListingCache,
    key: *const ExplorerListingKey,
) {
    unsafe { &mut *cache }.set_displayed(unsafe { key.as_ref() });
}

/// # Safety
/// Cache must be live and readable; key must be live or null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_listing_is_displayed(
    cache: *const ExplorerListingCache,
    key: *const ExplorerListingKey,
) -> bool {
    unsafe { key.as_ref() }.is_some_and(|key| unsafe { &*cache }.is_displayed(key))
}

/// # Safety
/// Cache must be live and readable; key must be live or null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_listing_peek(
    cache: *const ExplorerListingCache,
    key: *const ExplorerListingKey,
) -> u8 {
    unsafe { key.as_ref() }.map_or(0, |key| unsafe { &*cache }.peek(key))
}

/// # Safety
/// Cache must be live and exclusively accessible; key must be live or null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_listing_touch(
    cache: *mut ExplorerListingCache,
    key: *const ExplorerListingKey,
) {
    if let Some(key) = unsafe { key.as_ref() } {
        unsafe { &mut *cache }.touch(key);
    }
}

/// # Safety
/// Cache must be live and exclusively accessible; key must be live or null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_listing_discard(
    cache: *mut ExplorerListingCache,
    key: *const ExplorerListingKey,
) -> u8 {
    unsafe { key.as_ref() }.map_or(0, |key| unsafe { &mut *cache }.discard(key))
}

/// # Safety
/// Cache must be live and exclusively accessible.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_listing_remember(
    cache: *mut ExplorerListingCache,
    rows: usize,
) -> ExplorerListingChange {
    unsafe { &mut *cache }.remember(rows)
}
