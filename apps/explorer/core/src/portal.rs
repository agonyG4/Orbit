//! File chooser request lifetime and selection policy.
use crate::ExplorerCoreString;
use crate::backend_protocol::{array, strip_bom, view};
use std::ffi::c_void;

#[derive(Default)]
pub struct Portal {
    active: bool,
    multiple: bool,
    directory_only: bool,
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
    fn accept(
        &mut self,
        count: usize,
        mut is_directory: impl FnMut(usize) -> bool,
    ) -> PortalDecision {
        if !self.active {
            return decision("", 0);
        }
        self.active = false;
        let count = if self.multiple { count } else { count.min(1) };
        if count == 0 {
            decision("selection_required", 0)
        } else if self.directory_only && !(0..count).all(&mut is_directory) {
            decision("directory_required", 0)
        } else {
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
    };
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
    count: usize,
    probe: Option<Probe>,
    context: *mut c_void,
) -> PortalDecision {
    unsafe { &mut *portal }.accept(count, |index| {
        probe.is_some_and(|probe| unsafe { probe(context, index) })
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
}
