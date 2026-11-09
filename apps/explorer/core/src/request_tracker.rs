//! Request ownership and terminal/progress accounting at service boundaries.
use std::collections::HashMap;

#[derive(Default)]
pub struct RequestTracker {
    pending: HashMap<u64, RequestInfo>,
    active: u64,
    epoch: u64,
    reserved: bool,
}

#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct RequestInfo {
    kind: u8,
    progress: i32,
    found: bool,
}

#[repr(C)]
#[derive(Default)]
pub struct RequestReservation {
    epoch: u64,
    superseded: u64,
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_tracker_new() -> *mut RequestTracker {
    Box::into_raw(Box::new(RequestTracker::default()))
}

/// # Safety
/// State must be a live allocation returned by new, consumed once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_tracker_free(state: *mut RequestTracker) {
    drop(unsafe { Box::from_raw(state) });
}

/// # Safety
/// State must be live and exclusively accessible.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_tracker_insert(state: *mut RequestTracker, id: u64, kind: u8) {
    if id != 0 {
        unsafe { &mut *state }.pending.insert(
            id,
            RequestInfo {
                kind,
                progress: 0,
                found: true,
            },
        );
    }
}

/// # Safety
/// State must be live and exclusively accessible.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_tracker_request(
    state: *mut RequestTracker,
    id: u64,
    action: u8,
) -> RequestInfo {
    let pending = &mut unsafe { &mut *state }.pending;
    if action == 1 {
        return pending.remove(&id).unwrap_or_default();
    }
    if let Some(request) = pending.get_mut(&id) {
        if action == 2 {
            request.progress = request.progress.saturating_add(1);
        }
        *request
    } else {
        RequestInfo::default()
    }
}

/// # Safety
/// State must be live and exclusively accessible.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_tracker_reserve(
    state: *mut RequestTracker,
    replace: bool,
) -> RequestReservation {
    let state = unsafe { &mut *state };
    if !replace && (state.reserved || state.active != 0) {
        return RequestReservation::default();
    }
    state.epoch = state.epoch.wrapping_add(1).max(1);
    state.reserved = true;
    RequestReservation {
        epoch: state.epoch,
        superseded: std::mem::take(&mut state.active),
    }
}

/// # Safety
/// State must be live and readable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_tracker_reserved(
    state: *const RequestTracker,
    epoch: u64,
) -> bool {
    let state = unsafe { &*state };
    state.reserved && state.epoch == epoch
}

/// # Safety
/// State must be live and exclusively accessible.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_tracker_bind(
    state: *mut RequestTracker,
    epoch: u64,
    id: u64,
) -> bool {
    let state = unsafe { &mut *state };
    if !state.reserved || state.epoch != epoch {
        return false;
    }
    state.reserved = false;
    state.active = id;
    true
}

/// # Safety
/// State must be live and readable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_tracker_active(state: *const RequestTracker) -> u64 {
    unsafe { &*state }.active
}

fn active_matches(state: &RequestTracker, id: u64) -> bool {
    id != 0 && state.active == id
}

/// # Safety
/// State must be live and readable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_tracker_matches_active(
    state: *const RequestTracker,
    id: u64,
) -> bool {
    active_matches(unsafe { &*state }, id)
}

/// # Safety
/// State must be live and exclusively accessible.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_tracker_finish(state: *mut RequestTracker, id: u64) -> bool {
    unsafe { explorer_tracker_complete(state, id) != 0 }
}

/// # Safety
/// State must be live and exclusively accessible.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_tracker_complete(state: *mut RequestTracker, id: u64) -> u64 {
    let state = unsafe { &mut *state };
    if id == 0 || state.active != id {
        return 0;
    }
    state.active = 0;
    state.epoch
}

/// # Safety
/// State must be live and exclusively accessible.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_tracker_cancel_epoch(
    state: *mut RequestTracker,
    epoch: u64,
) -> u64 {
    let state = unsafe { &mut *state };
    if epoch == 0 || state.epoch != epoch {
        return 0;
    }
    state.reserved = false;
    std::mem::take(&mut state.active)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn active_request_matches_only_a_nonzero_current_id() {
        let tracker = RequestTracker {
            active: 42,
            ..RequestTracker::default()
        };

        assert!(active_matches(&tracker, 42));
        assert!(!active_matches(&tracker, 0));
        assert!(!active_matches(&tracker, 7));
    }

    #[test]
    fn superseded_reservation_cannot_bind_or_finish_the_new_request() {
        let mut tracker = RequestTracker::default();
        unsafe {
            let first = explorer_tracker_reserve(&mut tracker, false);
            assert!(explorer_tracker_bind(&mut tracker, first.epoch, 4));
            let second = explorer_tracker_reserve(&mut tracker, true);
            assert_eq!(second.superseded, 4);
            let third = explorer_tracker_reserve(&mut tracker, true);
            assert!(!explorer_tracker_bind(&mut tracker, second.epoch, 5));
            assert!(explorer_tracker_bind(&mut tracker, third.epoch, 6));
            assert!(!explorer_tracker_finish(&mut tracker, 4));
            assert!(explorer_tracker_finish(&mut tracker, 6));
            assert!(!explorer_tracker_finish(&mut tracker, 6));
        }
    }

    #[test]
    fn public_epoch_and_service_request_id_are_tracked_separately() {
        let mut tracker = RequestTracker::default();
        unsafe {
            let first = explorer_tracker_reserve(&mut tracker, true);
            assert!(explorer_tracker_bind(&mut tracker, first.epoch, 80));
            assert_eq!(explorer_tracker_cancel_epoch(&mut tracker, first.epoch), 80);
            assert_eq!(explorer_tracker_complete(&mut tracker, 80), 0);

            let next = explorer_tracker_reserve(&mut tracker, true);
            assert!(explorer_tracker_bind(&mut tracker, next.epoch, 81));
            assert_eq!(explorer_tracker_cancel_epoch(&mut tracker, first.epoch), 0);
            assert_eq!(explorer_tracker_complete(&mut tracker, 81), next.epoch);
            assert_eq!(explorer_tracker_complete(&mut tracker, 81), 0);
        }
    }
}
