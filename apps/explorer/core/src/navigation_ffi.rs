//! Synchronous navigation state and independently owned Qt projection batches.
#![deny(unsafe_op_in_unsafe_fn)]
use crate::navigation::{Action, Effect, Navigation, Snapshot};
use crate::{ExplorerCoreString, ExplorerCoreStringList};
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::{ptr, slice, str};
const OK: i32 = 0;
const INVALID: i32 = 1;
const PANIC: i32 = 2;

pub struct ExplorerNavigation(Navigation);
#[repr(C)]
pub struct ExplorerNavigationTab {
    pub id: i32,
    pub path: ExplorerCoreString,
    pub history: ExplorerCoreStringList,
    pub history_index: i32,
}
#[repr(C)]
pub struct ExplorerNavigationView {
    pub path: ExplorerCoreString,
    pub history: ExplorerCoreStringList,
    pub history_index: i32,
    pub tabs: *const ExplorerNavigationTab,
    pub tab_count: usize,
    pub active_index: i32,
    pub epoch: u64,
    pub effects: *const i32,
    pub effect_count: usize,
}
pub struct ExplorerNavigationSnapshot {
    value: Snapshot,
    history: Vec<ExplorerCoreString>,
    _tab_histories: Vec<Vec<ExplorerCoreString>>,
    tabs: Vec<ExplorerNavigationTab>,
    effects: Vec<i32>,
}
fn status(f: impl FnOnce() -> Result<(), i32>) -> i32 {
    match catch_unwind(AssertUnwindSafe(f)) {
        Ok(Ok(())) => OK,
        Ok(Err(error)) => error,
        Err(_) => PANIC,
    }
}
fn view(value: &str) -> ExplorerCoreString {
    ExplorerCoreString {
        data: value.as_ptr(),
        len: value.len(),
    }
}
fn views(values: &[String]) -> Vec<ExplorerCoreString> {
    values.iter().map(|v| view(v)).collect()
}
fn list(values: &[ExplorerCoreString]) -> ExplorerCoreStringList {
    ExplorerCoreStringList {
        items: values.as_ptr(),
        len: values.len(),
    }
}
unsafe fn input(value: ExplorerCoreString) -> Result<String, i32> {
    if value.len > isize::MAX as usize || (value.data.is_null() && value.len != 0) {
        return Err(INVALID);
    }
    let bytes = if value.len == 0 {
        &[]
    } else {
        // SAFETY: caller supplies the readable byte range for the call.
        unsafe { slice::from_raw_parts(value.data, value.len) }
    };
    str::from_utf8(bytes)
        .map(str::to_owned)
        .map_err(|_| INVALID)
}
fn snapshot(value: Snapshot, effects: Vec<Effect>) -> Box<ExplorerNavigationSnapshot> {
    let history = views(&value.history);
    let tab_histories: Vec<_> = value.tabs.iter().map(|t| views(&t.history)).collect();
    let tabs = value
        .tabs
        .iter()
        .zip(&tab_histories)
        .map(|(t, h)| ExplorerNavigationTab {
            id: t.id,
            path: view(&t.path),
            history: list(h),
            history_index: t.history_index,
        })
        .collect();
    Box::new(ExplorerNavigationSnapshot {
        value,
        history,
        _tab_histories: tab_histories,
        tabs,
        effects: effects.into_iter().map(|e| e as i32).collect(),
    })
}
#[unsafe(no_mangle)]
pub extern "C" fn explorer_navigation_new() -> *mut ExplorerNavigation {
    catch_unwind(|| Box::into_raw(Box::new(ExplorerNavigation(Navigation::default()))))
        .unwrap_or(ptr::null_mut())
}
/// # Safety
/// State is null or an allocation from new, freed exactly once after calls finish.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_navigation_free(state: *mut ExplorerNavigation) {
    if !state.is_null() {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            // SAFETY: caller transfers ownership back exactly once.
            drop(unsafe { Box::from_raw(state) });
        }));
    }
}
/// # Safety
/// State is null or live with no concurrent mutation/free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_navigation_epoch(state: *const ExplorerNavigation) -> u64 {
    if state.is_null() {
        return 0;
    }
    // SAFETY: caller guarantees shared access to the live navigation state.
    unsafe { (*state).0.snapshot().epoch }
}
/// # Safety
/// State live and exclusive, path readable UTF-8, output separate/writable. See navigation_core.h.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_navigation_apply(
    state: *mut ExplorerNavigation,
    operation: i32,
    first: i32,
    second: i32,
    path: ExplorerCoreString,
    out: *mut *mut ExplorerNavigationSnapshot,
) -> i32 {
    status(|| {
        if state.is_null() || out.is_null() {
            return Err(INVALID);
        }
        // SAFETY: copy borrowed input before mutating state.
        let path = unsafe { input(path) }?;
        let action = match operation {
            0 => Action::Navigate(path),
            1 => Action::Back,
            2 => Action::Forward,
            3 => Action::CreateTab(path),
            4 => Action::CloseTab(first),
            5 => Action::SwitchTab(first),
            6 => Action::MoveTab(first, second),
            7 => Action::CloseById(first),
            8 => Action::SwitchById(first),
            9 => Action::InvalidateDispatch,
            _ => return Err(INVALID),
        };
        // SAFETY: caller provides exclusive access to this live state and writable output.
        unsafe {
            let state = &mut (*state).0;
            let effects = state.apply(action);
            *out = Box::into_raw(snapshot(state.snapshot().clone(), effects));
        }
        Ok(())
    })
}
/// # Safety
/// Snapshot live until returned views are no longer used, with no concurrent destruction.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_navigation_view(
    input: *const ExplorerNavigationSnapshot,
) -> ExplorerNavigationView {
    if input.is_null() {
        return ExplorerNavigationView {
            path: view(""),
            history: list(&[]),
            history_index: -1,
            tabs: ptr::null(),
            tab_count: 0,
            active_index: 0,
            epoch: 0,
            effects: ptr::null(),
            effect_count: 0,
        };
    }
    // SAFETY: caller owns this immutable snapshot for the entire view use.
    let input = unsafe { &*input };
    ExplorerNavigationView {
        path: view(&input.value.path),
        history: list(&input.history),
        history_index: input.value.history_index,
        tabs: input.tabs.as_ptr(),
        tab_count: input.tabs.len(),
        active_index: input.value.active_index,
        epoch: input.value.epoch,
        effects: input.effects.as_ptr(),
        effect_count: input.effects.len(),
    }
}
/// # Safety
/// Snapshot null or returned allocation, freed exactly once after views expire.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_navigation_snapshot_free(input: *mut ExplorerNavigationSnapshot) {
    if !input.is_null() {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            // SAFETY: ownership transfers back exactly once.
            drop(unsafe { Box::from_raw(input) });
        }));
    }
}
/// # Safety
/// Live state with no concurrent mutation/free; out separate/writable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_navigation_tab_index(
    input: *const ExplorerNavigation,
    id: i32,
    out: *mut i32,
) -> i32 {
    status(|| {
        if input.is_null() || out.is_null() {
            return Err(INVALID);
        }
        // SAFETY: caller provides live shared state and separate writable output.
        unsafe { *out = (*input).0.tab_index_by_id(id) };
        Ok(())
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    unsafe fn apply(
        state: *mut ExplorerNavigation,
        op: i32,
        path: &str,
    ) -> *mut ExplorerNavigationSnapshot {
        let mut result = ptr::null_mut();
        // SAFETY: tests supply live state, valid UTF-8 and writable result.
        assert_eq!(
            unsafe { explorer_navigation_apply(state, op, 0, 0, view(path), &mut result) },
            OK
        );
        result
    }
    #[test]
    fn snapshots_own_utf8_and_history_after_state_mutation_and_destruction() {
        // SAFETY: all owned handles are live until freed exactly once, borrowed views expire with snapshots.
        unsafe {
            let state = explorer_navigation_new();
            let first = apply(state, 0, "/\u{feff}写真");
            let second = apply(state, 0, "recent://");
            explorer_navigation_snapshot_free(second);
            explorer_navigation_free(state);
            let saved = explorer_navigation_view(first);
            assert_eq!(input(saved.path).unwrap(), "/\u{feff}写真");
            assert_eq!(saved.history.len, 1);
            assert_eq!(saved.tab_count, 1);
            assert_eq!(
                input(ExplorerCoreString {
                    data: (*saved.tabs).path.data,
                    len: (*saved.tabs).path.len
                })
                .unwrap(),
                "/\u{feff}写真"
            );
            assert_eq!(saved.effect_count, 7);
            explorer_navigation_snapshot_free(first);
        }
    }
    #[test]
    fn malformed_abi_inputs_leave_navigation_intact() {
        // SAFETY: intentional null/malformed inputs are rejected; non-null buffers/outputs are readable/writable.
        unsafe {
            let state = explorer_navigation_new();
            let first = apply(state, 0, "/safe");
            explorer_navigation_snapshot_free(first);
            let mut out = ptr::null_mut();
            let bad = [0xff];
            assert_eq!(
                explorer_navigation_apply(
                    state,
                    0,
                    0,
                    0,
                    ExplorerCoreString {
                        data: bad.as_ptr(),
                        len: 1
                    },
                    &mut out
                ),
                INVALID
            );
            assert_eq!(
                explorer_navigation_apply(state, 99, 0, 0, view("/bad"), &mut out),
                INVALID
            );
            assert_eq!(
                explorer_navigation_apply(state, 0, 0, 0, view("/bad"), ptr::null_mut()),
                INVALID
            );
            assert_eq!(
                explorer_navigation_tab_index(ptr::null(), 1, ptr::null_mut()),
                INVALID
            );
            let snapshot = apply(state, 9, "");
            assert_eq!(
                input(explorer_navigation_view(snapshot).path).unwrap(),
                "/safe"
            );
            explorer_navigation_snapshot_free(snapshot);
            explorer_navigation_free(state);
        }
    }

    #[test]
    fn live_epoch_read_tracks_dispatch_invalidation_without_a_snapshot() {
        // SAFETY: the state remains live and serialized for all calls.
        unsafe {
            let state = explorer_navigation_new();
            let first = apply(state, 0, "/first");
            assert_eq!(
                explorer_navigation_epoch(state),
                explorer_navigation_view(first).epoch
            );
            explorer_navigation_snapshot_free(first);

            let invalidated = apply(state, 9, "");
            assert_eq!(
                explorer_navigation_epoch(state),
                explorer_navigation_view(invalidated).epoch
            );
            assert_eq!(explorer_navigation_epoch(state), 2);
            explorer_navigation_snapshot_free(invalidated);
            explorer_navigation_free(state);
        }
    }
}
