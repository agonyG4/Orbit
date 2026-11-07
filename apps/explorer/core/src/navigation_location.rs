//! Remote and virtual location classification for navigation and watching.
use crate::directory_index_ffi::ExplorerDirectoryKey;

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

/// # Safety
/// All descriptors must refer to readable UTF-16 for the call. Folded uses
/// Qt's case folding and the scheme flag comes from its URL parser.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_location_remote(
    path: ExplorerDirectoryKey,
    folded: ExplorerDirectoryKey,
    foreign_scheme: bool,
    network_root: ExplorerDirectoryKey,
    prefixes: ExplorerDirectoryKey,
) -> bool {
    let (Ok(path), Ok(folded), Ok(network_root), Ok(prefixes)) = (unsafe {
        (
            path.units(),
            folded.units(),
            network_root.units(),
            prefixes.units(),
        )
    }) else {
        return false;
    };
    remote(path, folded, foreign_scheme, network_root, prefixes)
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
}
