//! Owned device state/effect projections for Qt and shared settings canonicalization.
#![deny(unsafe_op_in_unsafe_fn)]
use crate::device::{Action, Device, Effect, Kind, ResultData, canonical_json};
use crate::{ExplorerCoreBytes, ExplorerCoreString};
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::{ptr, slice, str};
#[repr(C)]
pub struct ExplorerDeviceInput {
    id: u64,
    epoch: u64,
    path: ExplorerCoreString,
    target: ExplorerCoreString,
    text: ExplorerCoreString,
    mount_path: ExplorerCoreString,
    message: ExplorerCoreString,
    enabled: bool,
    automatic: bool,
    open_after: bool,
    ok: bool,
}
#[repr(C)]
pub struct ExplorerDeviceView {
    epoch: u64,
    request: u64,
    loading: bool,
    open_after: bool,
    accepted: bool,
    text: [ExplorerCoreString; 8],
    effects: *const i32,
    effect_count: usize,
    start_kind: i32,
    start_path: ExplorerCoreString,
    completed_ok: bool,
    completed_mount: ExplorerCoreString,
    completed_message: ExplorerCoreString,
}
pub struct ExplorerDevice(Device);
pub struct ExplorerDeviceSnapshot {
    state: Device,
    effects: Vec<Effect>,
    codes: Vec<i32>,
    accepted: bool,
}
fn status(f: impl FnOnce() -> Result<(), i32>) -> i32 {
    match catch_unwind(AssertUnwindSafe(f)) {
        Ok(Ok(())) => 0,
        Ok(Err(e)) => e,
        Err(_) => 2,
    }
}
fn view(s: &str) -> ExplorerCoreString {
    ExplorerCoreString {
        data: s.as_ptr(),
        len: s.len(),
    }
}
unsafe fn text(s: &ExplorerCoreString) -> Result<String, i32> {
    if s.len > isize::MAX as usize || (s.data.is_null() && s.len != 0) {
        return Err(1);
    }
    let bytes = if s.len == 0 {
        &[]
    } else {
        // SAFETY: calling export requires the readable range to remain live for this call.
        unsafe { slice::from_raw_parts(s.data, s.len) }
    };
    str::from_utf8(bytes).map(str::to_owned).map_err(|_| 1)
}
/// # Safety
/// Readable UTF-8 input and separate writable output; allocation transfers only on success.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_device_new(
    json: ExplorerCoreString,
    out: *mut *mut ExplorerDevice,
) -> i32 {
    status(|| {
        if out.is_null() {
            return Err(1);
        }
        // SAFETY: caller supplies readable bytes and separate writable output.
        unsafe {
            let json = text(&json)?;
            *out = Box::into_raw(Box::new(ExplorerDevice(Device::new(&json))));
        }
        Ok(())
    })
}
/// # Safety
/// Null or live returned state; free once after all calls finish.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_device_free(state: *mut ExplorerDevice) {
    if !state.is_null() {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            // SAFETY: caller transfers ownership back exactly once.
            drop(unsafe { Box::from_raw(state) });
        }));
    }
}
/// # Safety
/// Live exclusive state, readable input descriptors, separate writable output. See device_core.h.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_device_apply(
    state: *mut ExplorerDevice,
    operation: i32,
    input: *const ExplorerDeviceInput,
    out: *mut *mut ExplorerDeviceSnapshot,
) -> i32 {
    status(|| {
        if state.is_null() || input.is_null() || out.is_null() {
            return Err(1);
        }
        // SAFETY: caller supplies live input and its used readable UTF-8 ranges.
        let action = unsafe {
            let p = &*input;
            match operation {
                0 => Action::Read,
                1 => Action::Refresh,
                2..=4 => Action::Start {
                    kind: match operation {
                        3 => Kind::Unmount,
                        4 => Kind::Remount,
                        _ if p.automatic => Kind::MountAuto,
                        _ => Kind::Mount,
                    },
                    path: text(&p.path)?,
                    target: if operation == 2 {
                        String::new()
                    } else {
                        text(&p.target)?
                    },
                    open: operation != 3 && p.open_after,
                },
                5 => Action::Bound {
                    epoch: p.epoch,
                    id: p.id,
                },
                6 => Action::DevicesReady(p.id),
                7 => Action::OperationReady {
                    id: p.id,
                    result: ResultData {
                        ok: p.ok,
                        mount: text(&p.mount_path)?,
                        message: text(&p.message)?,
                    },
                },
                8 => Action::Failed {
                    id: p.id,
                    message: text(&p.message)?,
                },
                9 => Action::Toggle {
                    id: text(&p.text)?,
                    enabled: p.enabled,
                },
                10 => Action::Json(text(&p.text)?),
                _ => return Err(1),
            }
        };
        // SAFETY: caller grants exclusive access and a separate writable output.
        unsafe {
            let state = &mut (*state).0;
            let output = state.apply(action);
            let codes = output
                .effects
                .iter()
                .map(|e| match e {
                    Effect::Error => 0,
                    Effect::Loading => 1,
                    Effect::Operation => 2,
                    Effect::AutoMount => 3,
                    Effect::Devices => 4,
                    Effect::Start(_, _) => 5,
                    Effect::Finished(_) => 6,
                })
                .collect();
            *out = Box::into_raw(Box::new(ExplorerDeviceSnapshot {
                state: state.clone(),
                effects: output.effects,
                codes,
                accepted: output.accepted,
            }));
        }
        Ok(())
    })
}
/// # Safety
/// Snapshot remains live until all uses of returned borrowed views finish.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_device_view(
    input: *const ExplorerDeviceSnapshot,
) -> ExplorerDeviceView {
    let mut output = ExplorerDeviceView {
        epoch: 0,
        request: 0,
        loading: false,
        open_after: false,
        accepted: false,
        text: std::array::from_fn(|_| view("")),
        effects: ptr::null(),
        effect_count: 0,
        start_kind: -1,
        start_path: view(""),
        completed_ok: false,
        completed_mount: view(""),
        completed_message: view(""),
    };
    if input.is_null() {
        return output;
    }
    // SAFETY: caller retains the immutable snapshot throughout every borrowed view use.
    let input = unsafe { &*input };
    let s = &input.state;
    output.epoch = s.epoch;
    output.request = s.request();
    output.loading = s.loading;
    output.open_after = s.open;
    output.accepted = input.accepted;
    output.text = [
        &s.error,
        &s.operation_path,
        &s.operation_type,
        &s.operation_target,
        &s.last_mount,
        &s.last_unmount,
        &s.operation_error,
        &s.json,
    ]
    .map(|s| view(s));
    output.effects = input.codes.as_ptr();
    output.effect_count = input.codes.len();
    for effect in &input.effects {
        match effect {
            Effect::Start(kind, path) => {
                output.start_kind = match kind {
                    Kind::Refresh => 0,
                    Kind::Mount | Kind::MountAuto => 1,
                    Kind::Unmount => 2,
                    Kind::Remount => 3,
                };
                output.start_path = view(path);
            }
            Effect::Finished(r) => {
                output.completed_ok = r.ok;
                output.completed_mount = view(&r.mount);
                output.completed_message = view(&r.message);
            }
            _ => {}
        }
    }
    output
}
/// # Safety
/// Null or owned returned snapshot; free once after all borrowed view uses finish.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_device_snapshot_free(input: *mut ExplorerDeviceSnapshot) {
    if !input.is_null() {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            // SAFETY: caller transfers ownership back exactly once.
            drop(unsafe { Box::from_raw(input) });
        }));
    }
}
/// # Safety
/// Live shared state, readable UTF-8 identifier, separate writable output.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_device_is_auto_mount(
    state: *const ExplorerDevice,
    id: ExplorerCoreString,
    out: *mut bool,
) -> i32 {
    status(|| {
        if state.is_null() || out.is_null() {
            return Err(1);
        }
        // SAFETY: caller supplies live state, readable identifier and separate writable output.
        unsafe {
            let id = text(&id)?;
            *out = (*state).0.is_auto_mount(&id);
        }
        Ok(())
    })
}
/// # Safety
/// Readable UTF-8 input and separate writable output. Free returned bytes once with core_bytes_free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_device_canonical_ids(
    json: ExplorerCoreString,
    out: *mut ExplorerCoreBytes,
) -> i32 {
    status(|| {
        if out.is_null() {
            return Err(1);
        }
        // SAFETY: caller supplies a readable UTF-8 range.
        let json = unsafe { text(&json)? };
        let bytes = canonical_json(&json).into_bytes().into_boxed_slice();
        let len = bytes.len();
        // SAFETY: output is separate/writable; ownership transfers exactly once.
        unsafe {
            *out = ExplorerCoreBytes {
                data: Box::into_raw(bytes).cast::<u8>(),
                len,
            };
        }
        Ok(())
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    fn parameters() -> ExplorerDeviceInput {
        // SAFETY: repr(C) descriptor/scalar fields all have valid all-zero representations.
        unsafe { std::mem::zeroed() }
    }
    unsafe fn create(json: &str) -> *mut ExplorerDevice {
        let mut state = ptr::null_mut();
        // SAFETY: readable input and separate writable output remain live through the call.
        assert_eq!(unsafe { explorer_device_new(view(json), &mut state) }, 0);
        state
    }
    unsafe fn apply(
        state: *mut ExplorerDevice,
        op: i32,
        p: &ExplorerDeviceInput,
    ) -> *mut ExplorerDeviceSnapshot {
        let mut snapshot = ptr::null_mut();
        // SAFETY: test provides live state, readable input and separate writable output.
        assert_eq!(
            unsafe { explorer_device_apply(state, op, p, &mut snapshot) },
            0
        );
        snapshot
    }
    #[test]
    fn snapshots_own_utf8_after_input_and_state_destruction() {
        // SAFETY: handles/buffers remain live until their last borrowed use and are freed once.
        unsafe {
            let json = String::from(r#"["\ufeff写真"]"#);
            let state = create(&json);
            drop(json);
            let path = String::from("/dev/写真");
            let mut p = parameters();
            p.path = view(&path);
            p.open_after = true;
            let snapshot = apply(state, 2, &p);
            drop(path);
            let mut p = parameters();
            p.epoch = explorer_device_view(snapshot).epoch;
            p.id = 5;
            explorer_device_snapshot_free(apply(state, 5, &p));
            explorer_device_free(state);
            let saved = explorer_device_view(snapshot);
            assert_eq!(text(&saved.start_path).unwrap(), "/dev/写真");
            assert!(saved.open_after);
            assert!(text(&saved.text[7]).unwrap().contains('\u{feff}'));
            explorer_device_snapshot_free(snapshot);
        }
    }
    #[test]
    fn malformed_abi_inputs_leave_outputs_and_state_unchanged() {
        // SAFETY: malformed/null descriptors are intentionally rejected; live buffers/handles remain valid.
        unsafe {
            let state = create("[]");
            let mut p = parameters();
            let bad = [255];
            let mut output = ptr::null_mut();
            p.path = ExplorerCoreString {
                data: bad.as_ptr(),
                len: 1,
            };
            assert_eq!(explorer_device_apply(state, 2, &p, &mut output), 1);
            p.path = ExplorerCoreString {
                data: ptr::null(),
                len: 1,
            };
            assert_eq!(explorer_device_apply(state, 2, &p, &mut output), 1);
            p = parameters();
            assert_eq!(explorer_device_apply(state, 99, &p, &mut output), 1);
            assert_eq!(explorer_device_apply(state, 1, &p, ptr::null_mut()), 1);
            assert_eq!(
                explorer_device_apply(ptr::null_mut(), 1, &p, &mut output),
                1
            );
            assert!(output.is_null());
            let snapshot = apply(state, 0, &p);
            let saved = explorer_device_view(snapshot);
            assert_eq!(saved.epoch, 0);
            assert!(!saved.loading);
            explorer_device_snapshot_free(snapshot);
            explorer_device_free(state);
            let mut bytes = ExplorerCoreBytes {
                data: ptr::null_mut(),
                len: 0,
            };
            assert_eq!(
                explorer_device_canonical_ids(
                    ExplorerCoreString {
                        data: bad.as_ptr(),
                        len: 1
                    },
                    &mut bytes
                ),
                1
            );
            assert!(bytes.data.is_null());
            assert_eq!(
                explorer_device_canonical_ids(view("not-json"), &mut bytes),
                0
            );
            assert_eq!(
                text(&ExplorerCoreString {
                    data: bytes.data,
                    len: bytes.len
                })
                .unwrap(),
                "[]"
            );
            crate::explorer_core_bytes_free(bytes);
        }
    }
    #[test]
    fn refused_binding_finishes_operation_and_zero_failures_never_change_refresh_state() {
        // SAFETY: readable descriptors and live state/snapshots with separate writable outputs.
        unsafe {
            let state = create(r#"["usb"]"#);
            let mut answer = false;
            assert_eq!(
                explorer_device_is_auto_mount(state, view("usb"), &mut answer),
                0
            );
            assert!(answer);
            let mut p = parameters();
            p.path = view("/dev/usb");
            p.open_after = true;
            let start = apply(state, 2, &p);
            let epoch = explorer_device_view(start).epoch;
            explorer_device_snapshot_free(start);
            let mut p = parameters();
            p.epoch = epoch;
            let refusal = apply(state, 5, &p);
            let saved = explorer_device_view(refusal);
            assert!(!saved.open_after);
            assert!(text(&saved.text[1]).unwrap().is_empty());
            assert!(!text(&saved.text[6]).unwrap().is_empty());
            assert_eq!(*saved.effects.add(saved.effect_count - 1), 6);
            assert!(!saved.completed_ok);
            explorer_device_snapshot_free(refusal);
            let refresh = apply(state, 1, &parameters());
            explorer_device_snapshot_free(refresh);
            let mut p = parameters();
            p.message = view("zero failure");
            let ignored = apply(state, 8, &p);
            let saved = explorer_device_view(ignored);
            assert!(!saved.accepted);
            assert!(saved.loading);
            assert!(text(&saved.text[0]).unwrap().is_empty());
            explorer_device_snapshot_free(ignored);
            explorer_device_free(state);
        }
    }
}
