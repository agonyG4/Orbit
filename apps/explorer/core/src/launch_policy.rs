//! Launch command construction and provider selection.
use crate::backend_protocol::{Arguments, array, owned, strings};
use crate::{ExplorerCoreString, ExplorerCoreStringList};
use std::{ptr, str};

fn arguments(kind: u8, path: &str, files: &[&str], urls: &[&str]) -> Option<Arguments> {
    let flag = match kind {
        1 => "--file",
        2 | 4 => "--desktop",
        3 => "--windows",
        _ => return None,
    };
    if path.is_empty() {
        return None;
    }
    let mut arguments = vec![flag.to_owned(), path.to_owned()];
    if kind == 4 {
        for (flag, targets) in [("--file", files), ("--url", urls)] {
            for target in targets.iter().filter(|target| !target.is_empty()) {
                arguments.extend([flag.to_owned(), (*target).to_owned()]);
            }
        }
        if arguments.len() == 2 {
            return None;
        }
    }
    Some(Arguments(arguments))
}

/// # Safety
/// All descriptors and their UTF-8 ranges must be readable during the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_launch_arguments(
    kind: u8,
    path: ExplorerCoreString,
    files: ExplorerCoreStringList,
    urls: ExplorerCoreStringList,
) -> *mut Arguments {
    let (Some(path), Some(files), Some(urls)) = (
        unsafe { array(path.data, path.len) },
        unsafe { strings(&files) },
        unsafe { strings(&urls) },
    ) else {
        return ptr::null_mut();
    };
    owned(
        str::from_utf8(path)
            .ok()
            .and_then(|path| arguments(kind, path, &files, &urls)),
    )
}

/// # Safety
/// The path bytes must be readable; Qt supplies its case-folded path.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_launch_item(path: ExplorerCoreString, directory: bool) -> u8 {
    if directory {
        return 0;
    }
    let path = unsafe { array(path.data, path.len) }.unwrap_or_default();
    if path.ends_with(b".desktop") {
        2
    } else if path.ends_with(b".exe") || path.ends_with(b".msi") {
        3
    } else {
        1
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_wallpaper_provider(awww: bool, swww: bool) -> u8 {
    if awww {
        1
    } else if swww {
        2
    } else {
        0
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_wallpaper_subcommand() -> ExplorerCoreString {
    crate::backend_protocol::view(b"img")
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_wallpaper_exit(normal: bool, code: i32) -> bool {
    normal && code == 0
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_launch_error(valid: bool, missing: bool) -> ExplorerCoreString {
    crate::backend_protocol::view(if !valid {
        b"invalid_launch_spec"
    } else if missing {
        b"launcher_missing"
    } else {
        b""
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn desktop_targets_keep_order_and_omit_empty_arguments() {
        let result = arguments(
            4,
            "app.desktop",
            &["", "/first"],
            &["https://example.test", ""],
        )
        .unwrap();
        assert_eq!(
            result.0,
            [
                "--desktop",
                "app.desktop",
                "--file",
                "/first",
                "--url",
                "https://example.test"
            ]
        );
        assert!(arguments(4, "app.desktop", &[""], &[]).is_none());
    }
}
