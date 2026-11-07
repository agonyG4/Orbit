//! File chooser request lifetime and selection policy.
use crate::ExplorerCoreString;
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
