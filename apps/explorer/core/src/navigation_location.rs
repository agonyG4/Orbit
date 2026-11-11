//! Remote and virtual location classification for navigation and watching.
use crate::directory_index_ffi::ExplorerDirectoryKey;
use std::ffi::c_void;

const SLASH: u16 = b'/' as u16;
const COLON: u16 = b':' as u16;

fn virtual_location(path: &[u16]) -> bool {
    ["recent://", "trash://", "trash:///"]
        .into_iter()
        .any(|uri| path.iter().copied().eq(uri.encode_utf16()))
}

fn strip_trailing_slashes(mut path: &[u16]) -> &[u16] {
    while path.len() > 1 && path.last() == Some(&SLASH) {
        path = &path[..path.len() - 1];
    }
    path
}

fn is_space(unit: &u16) -> bool {
    char::from_u32(u32::from(*unit)).is_some_and(char::is_whitespace)
}

fn path_prefix(path: &[u16], prefix: &[u16]) -> bool {
    let prefix = &prefix[prefix.iter().take_while(|unit| is_space(unit)).count()..];
    let prefix = &prefix[..prefix.len()
        - prefix
            .iter()
            .rev()
            .take_while(|unit| is_space(unit))
            .count()];
    let prefix = strip_trailing_slashes(prefix);
    if prefix == [SLASH] {
        return path.starts_with(&[SLASH]);
    }
    !prefix.is_empty()
        && path
            .strip_prefix(prefix)
            .is_some_and(|tail| tail.is_empty() || tail[0] == SLASH)
}

fn remote(
    path: &[u16],
    folded: &[u16],
    foreign_scheme: bool,
    network_root: &[u16],
    prefixes: &[u16],
) -> bool {
    if virtual_location(path) {
        return false;
    }
    if foreign_scheme {
        return true;
    }

    let gvfs = (*b"/gvfs/").map(u16::from);
    let rclone = (*b"rclone").map(u16::from);
    let path = strip_trailing_slashes(path);
    let folded = strip_trailing_slashes(folded);
    folded.windows(gvfs.len()).any(|part| part == gvfs)
        || path_prefix(path, network_root)
        || prefixes
            .split(|&unit| unit == COLON)
            .any(|prefix| path_prefix(path, prefix))
        || folded.split(|&unit| unit == SLASH).any(|component| {
            component.strip_prefix(&rclone).is_some_and(|tail| {
                tail.is_empty() || tail[0] == u16::from(b'-') || tail[0] == u16::from(b'_')
            })
        })
}

#[repr(C)]
pub struct RemoteListingPlan {
    pub remote: bool,
    pub changed: bool,
    pub discard_cache: bool,
}

/// # Safety
/// `row_is_remote` must be callable with `context` for each requested index.
/// No row will be read when the path is already remote, and iteration stops
/// as soon as a remote row is found.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_location_remote_listing_plan(
    path_remote: bool,
    current_remote: bool,
    row_count: usize,
    context: *const c_void,
    row_is_remote: Option<unsafe extern "C" fn(*const c_void, usize) -> bool>,
) -> RemoteListingPlan {
    let remote = path_remote
        || row_is_remote.is_some_and(|read_row| {
            (0..row_count).any(|index| unsafe { read_row(context, index) })
        });
    RemoteListingPlan {
        remote,
        changed: current_remote != remote,
        discard_cache: remote,
    }
}

/// # Safety
/// All descriptors must refer to readable UTF-16 for the call. Folded uses
/// Qt's case folding and the scheme flag comes from its URL parser.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_location_remote(
    path: ExplorerDirectoryKey,
    folded: ExplorerDirectoryKey,
    foreign_scheme: bool,
) -> bool {
    let (Ok(path), Ok(folded)) = (unsafe { (path.units(), folded.units()) }) else {
        return false;
    };
    let environment = |name| {
        std::env::var_os(name)
            .map(|value| value.to_string_lossy().into_owned())
            .unwrap_or_default()
    };
    let runtime = environment("XDG_RUNTIME_DIR");
    let mut network_root = if runtime.is_empty() {
        format!("/run/user/{}", environment("UID"))
    } else {
        runtime
    };
    while network_root.len() > 1 && network_root.ends_with('/') {
        network_root.pop();
    }
    if !network_root.ends_with('/') {
        network_root.push('/');
    }
    network_root.push_str("gvfs");
    let network_root: Vec<u16> = network_root.encode_utf16().collect();
    let prefixes: Vec<u16> = environment("ASTREA_EXPLORER_REMOTE_PREFIXES")
        .encode_utf16()
        .collect();
    remote(path, folded, foreign_scheme, &network_root, &prefixes)
}

/// # Safety
/// Path must refer to readable UTF-16 for the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_location_should_watch(
    path: ExplorerDirectoryKey,
    remote: bool,
    searching: bool,
) -> bool {
    !remote
        && !searching
        && unsafe { path.units() }.is_ok_and(|path| !path.is_empty() && !virtual_location(path))
}

#[cfg(test)]
mod tests {
    use super::*;

    unsafe extern "C" fn remote_row(context: *const c_void, index: usize) -> bool {
        unsafe { *context.cast::<bool>().add(index) }
    }

    unsafe extern "C" fn invalid_if_read(_: *const c_void, _: usize) -> bool {
        panic!("rows must not be read when the path is already remote")
    }

    fn classify(path: &str, prefixes: &str) -> bool {
        remote(
            &path.encode_utf16().collect::<Vec<_>>(),
            &path.to_ascii_lowercase().encode_utf16().collect::<Vec<_>>(),
            false,
            &"/run/user/1000/gvfs".encode_utf16().collect::<Vec<_>>(),
            &prefixes.encode_utf16().collect::<Vec<_>>(),
        )
    }

    #[test]
    fn configured_prefixes_match_only_whole_path_components() {
        assert!(classify("/mnt/Remote/child/", " : /mnt/Remote/// :"));
        assert!(classify("/mnt/Remote/", "/mnt/Remote"));
        assert!(!classify("/mnt/Remote2/child", "/mnt/Remote"));
        assert!(!classify("/mnt/remote/child", "/mnt/Remote"));
        assert!(classify("/mnt/Remote", "/"));
    }

    #[test]
    fn recognizes_gvfs_and_rclone_components() {
        assert!(classify("/run/user/1000/gvfs/", ""));
        assert!(classify("/other/GvFs/share", ""));
        assert!(classify("/mount/RCLONE_backup/photos", ""));
        assert!(classify("/mount/rclone-photos", ""));
        assert!(!classify("/mount/my-rclone/photos", ""));
        assert!(!classify("/mount/rclone2/photos", ""));
    }

    #[test]
    fn remote_listing_plan_aggregates_rows_and_short_circuits() {
        let rows = [false, true, false];
        // SAFETY: callback reads exactly the three boolean rows above.
        let plan = unsafe {
            explorer_location_remote_listing_plan(
                false,
                false,
                rows.len(),
                rows.as_ptr().cast(),
                Some(remote_row),
            )
        };
        assert!(plan.remote && plan.changed && plan.discard_cache);

        // SAFETY: path classification alone is sufficient; callback is never called.
        let path_only = unsafe {
            explorer_location_remote_listing_plan(
                true,
                true,
                usize::MAX,
                std::ptr::null(),
                Some(invalid_if_read),
            )
        };
        assert!(path_only.remote && !path_only.changed && path_only.discard_cache);
    }
}
