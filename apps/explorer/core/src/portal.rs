//! File chooser request lifetime and selection policy.
use crate::ExplorerCoreString;
use crate::backend_protocol::{array, strip_bom, view};
use std::ffi::c_void;

fn write_result(primary: &str, fallback: &str, json: &str) -> bool {
    let path = if primary.is_empty() {
        fallback
    } else {
        primary
    };
    if path.is_empty() || json.is_empty() {
        return false;
    }
    let mut contents = json.as_bytes().to_vec();
    contents.push(b'\n');
    crate::recent::save_atomic_existing_parent(std::path::Path::new(path), &contents).is_ok()
}

/// # Safety
/// Each argument is a readable UTF-8 byte range for the duration of the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_portal_write_result(
    primary: ExplorerCoreString,
    fallback: ExplorerCoreString,
    json: ExplorerCoreString,
) -> bool {
    std::panic::catch_unwind(|| {
        // SAFETY: caller guarantees readable ranges for the call.
        let (Some(primary), Some(fallback), Some(json)) = (unsafe {
            (
                array(primary.data, primary.len),
                array(fallback.data, fallback.len),
                array(json.data, json.len),
            )
        }) else {
            return false;
        };
        let (Ok(primary), Ok(fallback), Ok(json)) = (
            std::str::from_utf8(primary),
            std::str::from_utf8(fallback),
            std::str::from_utf8(json),
        ) else {
            return false;
        };
        write_result(primary, fallback, json)
    })
    .unwrap_or(false)
}

#[derive(Default)]
pub struct Portal {
    active: bool,
    multiple: bool,
    directory_only: bool,
    selected_paths: Vec<Vec<u16>>,
}

#[repr(C)]
pub struct PortalDecision {
    reason: ExplorerCoreString,
    accepted_count: usize,
}

fn decision(reason: &'static str, accepted_count: usize) -> PortalDecision {
    PortalDecision {
        reason: ExplorerCoreString {
            data: reason.as_ptr(),
            len: reason.len(),
        },
        accepted_count,
    }
}

impl Portal {
    fn accept(&mut self, mut is_directory: impl FnMut(usize, &[u16]) -> bool) -> PortalDecision {
        if !self.active {
            return decision("", 0);
        }
        self.active = false;
        let count = if self.multiple {
            self.selected_paths.len()
        } else {
            self.selected_paths.len().min(1)
        };
        if count == 0 {
            decision("selection_required", 0)
        } else if self.directory_only
            && !self
                .selected_paths
                .iter()
                .take(count)
                .enumerate()
                .all(|(index, path)| is_directory(index, path))
        {
            decision("directory_required", 0)
        } else {
            self.selected_paths.truncate(count);
            decision("accepted", count)
        }
    }
}

type Probe = unsafe extern "C" fn(*mut c_void, usize) -> bool;

#[unsafe(no_mangle)]
pub extern "C" fn explorer_portal_new() -> *mut Portal {
    Box::into_raw(Box::new(Portal::default()))
}

/// # Safety
/// The pointer must be live and owned by the caller; consumed once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_portal_free(portal: *mut Portal) {
    drop(unsafe { Box::from_raw(portal) });
}

/// # Safety
/// The portal must be live and exclusively accessible.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_portal_begin(
    portal: *mut Portal,
    multiple: bool,
    directory_only: bool,
) {
    *unsafe { &mut *portal } = Portal {
        active: true,
        multiple,
        directory_only,
        selected_paths: Vec::new(),
    };
}

pub type SelectionItem =
    unsafe extern "C" fn(*mut c_void, usize, *mut *const u16, *mut usize) -> bool;

/// # Safety
/// Portal and callback context must be live for the duration of this call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_portal_set_selection(
    portal: *mut Portal,
    count: usize,
    item: Option<SelectionItem>,
    context: *mut c_void,
) -> bool {
    let portal = unsafe { &mut *portal };
    if !portal.active {
        return false;
    }
    let Some(item) = item else {
        return false;
    };
    let mut paths = Vec::with_capacity(count);
    for index in 0..count {
        let mut data = std::ptr::null();
        let mut len = 0;
        if !unsafe { item(context, index, &mut data, &mut len) }
            || len > (isize::MAX as usize) / std::mem::size_of::<u16>()
            || (data.is_null() && len != 0)
        {
            return false;
        }
        let path = if len == 0 {
            Vec::new()
        } else {
            unsafe { std::slice::from_raw_parts(data, len) }.to_vec()
        };
        paths.push(path);
    }
    if portal.selected_paths == paths {
        return false;
    }
    portal.selected_paths = paths;
    true
}

#[repr(C)]
pub struct PortalUtf16String {
    data: *const u16,
    len: usize,
}

/// # Safety
/// Portal must be live. The returned slice borrows it until its next mutation.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_portal_selected_count(portal: *const Portal) -> usize {
    unsafe { &*portal }.selected_paths.len()
}

/// # Safety
/// Portal must be live and index must be below selected_count.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_portal_selected_path(
    portal: *const Portal,
    index: usize,
) -> PortalUtf16String {
    let path = &unsafe { &*portal }.selected_paths[index];
    PortalUtf16String {
        data: path.as_ptr(),
        len: path.len(),
    }
}

/// # Safety
/// The portal must be live and readable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_portal_active(portal: *const Portal) -> bool {
    unsafe { &*portal }.active
}

/// # Safety
/// The portal must be live and exclusively accessible. The callback is
/// synchronous and must not reenter the portal or unwind across this call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_portal_accept(
    portal: *mut Portal,
    probe: Option<Probe>,
    context: *mut c_void,
) -> PortalDecision {
    unsafe { &mut *portal }.accept(|index, path| {
        if path.first() == Some(&u16::from(b':')) {
            return probe.is_some_and(|probe| unsafe { probe(context, index) });
        }
        std::fs::metadata(String::from_utf16_lossy(path)).is_ok_and(|metadata| metadata.is_dir())
    })
}

/// # Safety
/// The portal must be live and exclusively accessible.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_portal_cancel(portal: *mut Portal, action: u8) -> PortalDecision {
    let portal = unsafe { &mut *portal };
    let reason = match action {
        1 => "rejected",
        2 => "closed",
        3 => "consumer_died",
        4 => "timeout",
        _ => return decision("", 0),
    };
    if std::mem::take(&mut portal.active) {
        decision(reason, 0)
    } else {
        decision("", 0)
    }
}

pub struct PortalStartupOptions {
    mode: String,
    start_folder: Option<String>,
    multiple: bool,
}

impl PortalStartupOptions {
    fn parse(json: &[u8]) -> Self {
        let json: serde_json::Value = serde_json::from_slice(strip_bom(json)).unwrap_or_default();
        Self {
            mode: json["mode"].as_str().unwrap_or("open_file").into(),
            start_folder: json["startFolder"].as_str().map(str::to_owned),
            multiple: json["multiple"].as_bool().unwrap_or(false),
        }
    }
}

#[repr(C)]
pub struct PortalStartupView {
    mode: ExplorerCoreString,
    start_folder: ExplorerCoreString,
    has_start_folder: bool,
    multiple: bool,
    directory_only: bool,
}

/// # Safety
/// The JSON bytes must be readable during the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_portal_startup_parse(
    json: ExplorerCoreString,
) -> *mut PortalStartupOptions {
    let json = unsafe { array(json.data, json.len) }.unwrap_or_default();
    Box::into_raw(Box::new(PortalStartupOptions::parse(json)))
}

/// # Safety
/// Consume a live plan exactly once, or pass null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_portal_startup_free(options: *mut PortalStartupOptions) {
    if !options.is_null() {
        drop(unsafe { Box::from_raw(options) });
    }
}

/// # Safety
/// Options must be live. The returned strings borrow the options.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_portal_startup_view(
    options: &PortalStartupOptions,
) -> PortalStartupView {
    PortalStartupView {
        mode: view(options.mode.as_bytes()),
        start_folder: view(
            options
                .start_folder
                .as_deref()
                .unwrap_or_default()
                .as_bytes(),
        ),
        has_start_folder: options.start_folder.is_some(),
        multiple: options.multiple,
        directory_only: options.mode == "select_folder",
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn writes_portal_result_to_primary_or_fallback_without_creating_directories() {
        let directory = tempfile::tempdir().unwrap();
        let primary = directory.path().join("primary.json");
        let fallback = directory.path().join("fallback.json");
        let primary = primary.to_str().unwrap();
        let fallback = fallback.to_str().unwrap();
        assert!(write_result(primary, fallback, "{\"ok\":true}"));
        assert_eq!(std::fs::read(primary).unwrap(), b"{\"ok\":true}\n");
        assert!(!std::path::Path::new(fallback).exists());
        assert!(write_result("", fallback, "[]"));
        assert_eq!(std::fs::read(fallback).unwrap(), b"[]\n");
        assert!(!write_result("", fallback, ""));
        let missing = directory.path().join("missing/result.json");
        assert!(!write_result(missing.to_str().unwrap(), fallback, "{}"));
        assert!(!missing.parent().unwrap().exists());
    }

    unsafe extern "C" fn selection_item(
        context: *mut c_void,
        index: usize,
        data: *mut *const u16,
        len: *mut usize,
    ) -> bool {
        let items = unsafe { &*(context as *const Vec<Vec<u16>>) };
        let Some(item) = items.get(index) else {
            return false;
        };
        unsafe {
            *data = item.as_ptr();
            *len = item.len();
        }
        true
    }

    #[test]
    fn ffi_selection_reports_changes_and_preserves_utf16_items() {
        let mut portal = Portal {
            active: true,
            ..Portal::default()
        };
        let first = vec![vec![0xd800], vec![97], vec![97]];
        let changed = unsafe {
            explorer_portal_set_selection(
                &mut portal,
                first.len(),
                Some(selection_item),
                (&first as *const Vec<Vec<u16>>).cast_mut().cast(),
            )
        };
        assert!(changed);
        assert_eq!(portal.selected_paths, first);

        let same = unsafe {
            explorer_portal_set_selection(
                &mut portal,
                first.len(),
                Some(selection_item),
                (&first as *const Vec<Vec<u16>>).cast_mut().cast(),
            )
        };
        assert!(!same);
    }

    #[test]
    fn startup_distinguishes_absent_and_explicit_empty_start_folder() {
        let options = PortalStartupOptions::parse(
            br#"{"mode":"select_folder","startFolder":"","multiple":true}"#,
        );
        assert_eq!(options.mode, "select_folder");
        assert_eq!(options.start_folder.as_deref(), Some(""));
        assert!(options.multiple);

        let defaults =
            PortalStartupOptions::parse(br#"{"mode":false,"startFolder":3,"multiple":"true"}"#);
        assert_eq!(defaults.mode, "open_file");
        assert_eq!(defaults.start_folder, None);
        assert!(!defaults.multiple);
    }

    #[test]
    fn selection_compares_exact_utf16_order_and_duplicates() {
        let mut portal = Portal {
            active: true,
            ..Portal::default()
        };
        portal.selected_paths = vec![vec![0xd800], vec![b'a' as u16], vec![b'a' as u16]];
        assert_eq!(portal.selected_paths, [vec![0xd800], vec![97], vec![97]]);
        assert_ne!(portal.selected_paths, [vec![97], vec![0xd800], vec![97]]);
    }

    #[test]
    fn accept_keeps_only_first_path_in_single_selection_mode() {
        let mut portal = Portal {
            active: true,
            multiple: false,
            selected_paths: vec![vec![1], vec![2]],
            ..Portal::default()
        };
        let result = portal.accept(|_, _| false);
        assert_eq!(result.accepted_count, 1);
        assert_eq!(portal.selected_paths, [vec![1]]);
    }

    #[test]
    fn failed_directory_probe_does_not_trim_selection() {
        let mut portal = Portal {
            active: true,
            multiple: false,
            directory_only: true,
            selected_paths: vec![vec![1], vec![2]],
        };
        let result = portal.accept(|_, _| false);
        assert_eq!(result.accepted_count, 0);
        assert!(!portal.active);
        assert_eq!(portal.selected_paths, [vec![1], vec![2]]);
    }
}
