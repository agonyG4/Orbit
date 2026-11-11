//! Launch command construction and provider selection.
use crate::backend_protocol::{Arguments, array, owned, strings};
use crate::directory_index_ffi::ExplorerDirectoryKey;
use crate::{ExplorerCoreString, ExplorerCoreStringList};
use std::{collections::HashSet, ptr, str};

#[derive(Default)]
struct WallpaperRequests {
    next_id: u64,
    active: HashSet<u64>,
}

impl WallpaperRequests {
    fn begin(&mut self) -> u64 {
        let id = self.next_id;
        self.next_id = self.next_id.wrapping_add(1).max(1);
        self.active.insert(id);
        id
    }

    fn terminal(
        &mut self,
        id: u64,
        normal_exit: bool,
        exit_code: i32,
        has_error_text: bool,
    ) -> ExplorerWallpaperTerminal {
        if !self.active.remove(&id) {
            return ExplorerWallpaperTerminal {
                accepted: false,
                ok: false,
                error_kind: 0,
            };
        }
        let ok = explorer_wallpaper_exit(normal_exit, exit_code);
        let error_kind = if ok {
            0
        } else if has_error_text {
            1
        } else {
            2
        };
        ExplorerWallpaperTerminal {
            accepted: true,
            ok,
            error_kind,
        }
    }
}

#[repr(C)]
pub struct ExplorerWallpaperRequests(WallpaperRequests);

#[repr(C)]
#[derive(Clone, Copy)]
pub struct ExplorerWallpaperTerminal {
    pub accepted: bool,
    pub ok: bool,
    /// 0 = no error, 1 = use the supplied stderr/process error, 2 = fallback text.
    pub error_kind: u8,
}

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

fn wallpaper_program() -> String {
    let paths = std::env::var_os("PATH")
        .map(|value| value.to_string_lossy().into_owned())
        .unwrap_or_default();
    let current = std::env::current_dir().unwrap_or_default();
    for program in ["awww", "swww"] {
        for directory in paths.split(':').filter(|entry| !entry.is_empty()) {
            let candidate = std::path::Path::new(directory).join(program);
            let absolute = if candidate.is_absolute() {
                candidate
            } else {
                current.join(candidate)
            };
            let path = crate::mime_apps::clean_path(&absolute.to_string_lossy());
            if std::fs::metadata(&path).is_ok_and(|metadata| metadata.is_file())
                && crate::runtime_paths::access_path(&path, libc::X_OK)
            {
                return path;
            }
        }
    }
    String::new()
}

/// Returns an owned buffer, released using `explorer_backend_buffer_free`.
#[unsafe(no_mangle)]
pub extern "C" fn explorer_wallpaper_resolve_program() -> *mut crate::backend_protocol::Buffer {
    std::panic::catch_unwind(|| crate::backend_protocol::Buffer(wallpaper_program().into_bytes()))
        .ok()
        .map_or(std::ptr::null_mut(), |buffer| {
            Box::into_raw(Box::new(buffer))
        })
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
pub extern "C" fn explorer_wallpaper_requests_new() -> *mut ExplorerWallpaperRequests {
    Box::into_raw(Box::new(ExplorerWallpaperRequests(WallpaperRequests {
        next_id: 1,
        active: HashSet::new(),
    })))
}

/// # Safety
/// `state` must be a pointer returned by `explorer_wallpaper_requests_new`, used only on its owning thread.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_wallpaper_requests_free(state: *mut ExplorerWallpaperRequests) {
    if !state.is_null() {
        drop(unsafe { Box::from_raw(state) });
    }
}

/// # Safety
/// `state` must be a live request state returned by `explorer_wallpaper_requests_new`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_wallpaper_request_begin(
    state: *mut ExplorerWallpaperRequests,
) -> u64 {
    let Some(state) = (unsafe { state.as_mut() }) else {
        return 0;
    };
    state.0.begin()
}

/// # Safety
/// `state` must be a live request state; serialized calls on its owning thread are required.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_wallpaper_request_terminal(
    state: *mut ExplorerWallpaperRequests,
    id: u64,
    normal_exit: bool,
    exit_code: i32,
    has_error_text: bool,
) -> ExplorerWallpaperTerminal {
    let Some(state) = (unsafe { state.as_mut() }) else {
        return ExplorerWallpaperTerminal {
            accepted: false,
            ok: false,
            error_kind: 0,
        };
    };
    state.0.terminal(id, normal_exit, exit_code, has_error_text)
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_wallpaper_unavailable_error() -> ExplorerCoreString {
    crate::backend_protocol::view(b"no supported wallpaper command is installed")
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_wallpaper_failure_error() -> ExplorerCoreString {
    crate::backend_protocol::view(b"wallpaper command failed")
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

/// # Safety
/// The program descriptor must be readable for the duration of the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_launch_program_missing(program: ExplorerDirectoryKey) -> bool {
    let Ok(program) = (unsafe { program.units() }) else {
        return true;
    };
    if program.first() == Some(&u16::from(b':')) {
        return true;
    }
    crate::runtime_paths::is_qt_absolute_path(program)
        && !crate::runtime_paths::executable_access(program)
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

    #[test]
    fn wallpaper_request_ids_are_unique_and_terminal_is_published_once() {
        let mut requests = WallpaperRequests {
            next_id: 1,
            active: HashSet::new(),
        };
        let first = requests.begin();
        let second = requests.begin();
        assert_ne!(first, second);
        assert!(requests.terminal(first, true, 0, false).accepted);
        assert!(!requests.terminal(first, true, 0, false).accepted);
        assert!(requests.active.contains(&second));
    }

    #[test]
    fn wallpaper_terminal_selects_error_fallback_and_success_policy() {
        let mut requests = WallpaperRequests {
            next_id: 1,
            active: HashSet::new(),
        };
        let success = requests.begin();
        let stderr_failure = requests.begin();
        let fallback_failure = requests.begin();
        assert_eq!(requests.terminal(success, true, 0, false).error_kind, 0);
        assert_eq!(
            requests.terminal(stderr_failure, true, 1, true).error_kind,
            1
        );
        let result = requests.terminal(fallback_failure, false, 0, false);
        assert!(!result.ok);
        assert_eq!(result.error_kind, 2);
    }
}
