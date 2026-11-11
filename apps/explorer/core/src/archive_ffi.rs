//! Typed archive protocol and independent Qt projection/effect snapshots.
#![deny(unsafe_op_in_unsafe_fn)]
use crate::archive::{
    Action, Archive, Capability, Effect, Numbers, Progress, Request, ResultData, qt_file_name,
    qt_trimmed, stem,
};
use crate::{ExplorerCoreBytes, ExplorerCoreString, ExplorerCoreStringList};
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::{ptr, slice, str};
#[repr(C)]
#[derive(Clone, Copy)]
pub struct ExplorerArchiveNumbers {
    done: i32,
    total: i32,
    bytes_done: i64,
    bytes_total: i64,
    progress: f64,
    percent: i32,
}
#[repr(C)]
pub struct ExplorerArchiveCapability {
    id: ExplorerCoreString,
    label: ExplorerCoreString,
    extension: ExplorerCoreString,
    extension_lower: ExplorerCoreString,
    create: bool,
    extract: bool,
    profiles: ExplorerCoreStringList,
    create_provider: ExplorerCoreString,
    extract_provider: ExplorerCoreString,
    create_password: bool,
    extract_password: bool,
}
#[repr(C)]
pub struct ExplorerArchiveRequest {
    kind: ExplorerCoreString,
    sources: ExplorerCoreStringList,
    path: ExplorerCoreString,
    destination: ExplorerCoreString,
    format: ExplorerCoreString,
    profile: ExplorerCoreString,
    password: ExplorerCoreString,
    policy: ExplorerCoreString,
    mode: ExplorerCoreString,
}
#[repr(C)]
pub struct ExplorerArchiveResult {
    operation: ExplorerCoreString,
    state: ExplorerCoreString,
    error_code: ExplorerCoreString,
    error_message: ExplorerCoreString,
    destination: ExplorerCoreString,
    phase: ExplorerCoreString,
    numbers: ExplorerArchiveNumbers,
    capabilities: *const ExplorerArchiveCapability,
    capability_count: usize,
}
#[repr(C)]
pub struct ExplorerArchiveProgress {
    operation: ExplorerCoreString,
    phase: ExplorerCoreString,
    numbers: ExplorerArchiveNumbers,
    path: ExplorerCoreString,
    name: ExplorerCoreString,
    status: ExplorerCoreString,
}
#[repr(C)]
pub struct ExplorerArchiveInput {
    id: u64,
    epoch: u64,
    request: ExplorerArchiveRequest,
    filename: ExplorerCoreString,
    lower_filename: ExplorerCoreString,
    lower_path: ExplorerCoreString,
    current: ExplorerCoreString,
    parent: ExplorerCoreString,
    conflict_name: ExplorerCoreString,
    text: ExplorerCoreString,
    result: ExplorerArchiveResult,
    progress: ExplorerArchiveProgress,
    qt_path_fallback: bool,
}
#[repr(C)]
pub struct ExplorerArchiveView {
    request: u64,
    epoch: u64,
    revision: i32,
    running: bool,
    password_prompt: bool,
    conflict: bool,
    occupied: bool,
    accepted: bool,
    numbers: ExplorerArchiveNumbers,
    text: [ExplorerCoreString; 16],
    capabilities: *const ExplorerArchiveCapability,
    capability_count: usize,
    effects: *const i32,
    effect_count: usize,
    start: ExplorerArchiveRequest,
    cancel_id: u64,
    completed_id: u64,
    selected: ExplorerCoreString,
    completed_operation: ExplorerCoreString,
    completed_ok: bool,
    waiting_cancel: bool,
    completed_result: ExplorerArchiveResult,
}
pub struct ExplorerArchive(Archive);
#[repr(C)]
pub struct ExplorerArchiveQtString {
    data: *const u16,
    len: usize,
}
#[repr(C)]
pub struct ExplorerArchiveQtBuffer {
    data: *mut u16,
    len: usize,
}
pub struct ExplorerArchiveSnapshot {
    state: Archive,
    effects: Vec<Effect>,
    accepted: bool,
    remaining: String,
    _profiles: Vec<Vec<ExplorerCoreString>>,
    capabilities: Vec<ExplorerArchiveCapability>,
    codes: Vec<i32>,
    start_sources: Vec<ExplorerCoreString>,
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
fn list(v: &[ExplorerCoreString]) -> ExplorerCoreStringList {
    ExplorerCoreStringList {
        items: v.as_ptr(),
        len: v.len(),
    }
}
unsafe fn array<'a, T>(p: *const T, n: usize) -> Result<&'a [T], i32> {
    if n > isize::MAX as usize / size_of::<T>() || (p.is_null() && n != 0) {
        return Err(1);
    }
    if n == 0 {
        Ok(&[])
    } else {
        // SAFETY: caller supplies the aligned readable range for this call.
        Ok(unsafe { slice::from_raw_parts(p, n) })
    }
}
unsafe fn text(s: &ExplorerCoreString) -> Result<String, i32> {
    // SAFETY: calling export requires these readable input bytes.
    str::from_utf8(unsafe { array(s.data, s.len) }?)
        .map(str::to_owned)
        .map_err(|_| 1)
}
unsafe fn strings(s: &ExplorerCoreStringList) -> Result<Vec<String>, i32> {
    // SAFETY: caller supplies readable descriptors and nested UTF-8 ranges.
    unsafe { array(s.items, s.len)? }
        .iter()
        .map(|s| unsafe { text(s) })
        .collect()
}
fn numbers(n: ExplorerArchiveNumbers) -> Numbers {
    Numbers {
        done: n.done,
        total: n.total,
        bytes_done: n.bytes_done,
        bytes_total: n.bytes_total,
        progress: n.progress,
        percent: n.percent,
    }
}
fn numbers_view(n: &Numbers) -> ExplorerArchiveNumbers {
    ExplorerArchiveNumbers {
        done: n.done,
        total: n.total,
        bytes_done: n.bytes_done,
        bytes_total: n.bytes_total,
        progress: n.progress,
        percent: n.percent,
    }
}
unsafe fn capabilities(r: &ExplorerArchiveResult) -> Result<Vec<Capability>, i32> {
    // SAFETY: caller supplies readable capability array and nested strings/lists.
    unsafe { array(r.capabilities, r.capability_count)? }
        .iter()
        .map(|c| unsafe {
            Ok(Capability {
                id: text(&c.id)?,
                label: text(&c.label)?,
                extension: text(&c.extension)?,
                extension_lower: text(&c.extension_lower)?,
                create: c.create,
                extract: c.extract,
                profiles: strings(&c.profiles)?,
                create_provider: text(&c.create_provider)?,
                extract_provider: text(&c.extract_provider)?,
                create_password: c.create_password,
                extract_password: c.extract_password,
            })
        })
        .collect()
}
unsafe fn result(r: &ExplorerArchiveResult) -> Result<ResultData, i32> {
    // SAFETY: caller supplies all readable nested input descriptors.
    unsafe {
        Ok(ResultData {
            operation: text(&r.operation)?,
            state: text(&r.state)?,
            error_code: text(&r.error_code)?,
            error_message: text(&r.error_message)?,
            destination: text(&r.destination)?,
            phase: text(&r.phase)?,
            numbers: numbers(r.numbers),
            capabilities: capabilities(r)?,
        })
    }
}
fn request_view(r: &Request, sources: &[ExplorerCoreString]) -> ExplorerArchiveRequest {
    ExplorerArchiveRequest {
        kind: view(&r.kind),
        sources: list(sources),
        path: view(&r.path),
        destination: view(&r.destination),
        format: view(&r.format),
        profile: view(&r.profile),
        password: view(&r.password),
        policy: view(&r.policy),
        mode: view(&r.mode),
    }
}
fn empty_request() -> ExplorerArchiveRequest {
    ExplorerArchiveRequest {
        kind: view(""),
        sources: list(&[]),
        path: view(""),
        destination: view(""),
        format: view(""),
        profile: view(""),
        password: view(""),
        policy: view(""),
        mode: view(""),
    }
}
fn result_view(r: &ResultData) -> ExplorerArchiveResult {
    ExplorerArchiveResult {
        operation: view(&r.operation),
        state: view(&r.state),
        error_code: view(&r.error_code),
        error_message: view(&r.error_message),
        destination: view(&r.destination),
        phase: view(&r.phase),
        numbers: numbers_view(&r.numbers),
        capabilities: ptr::null(),
        capability_count: 0,
    }
}
fn empty_result() -> ExplorerArchiveResult {
    ExplorerArchiveResult {
        operation: view(""),
        state: view(""),
        error_code: view(""),
        error_message: view(""),
        destination: view(""),
        phase: view(""),
        numbers: numbers_view(&Numbers::default()),
        capabilities: ptr::null(),
        capability_count: 0,
    }
}
fn snapshot(state: Archive, effects: Vec<Effect>, accepted: bool) -> Box<ExplorerArchiveSnapshot> {
    let profiles: Vec<Vec<_>> = state
        .capabilities
        .iter()
        .map(|c| c.profiles.iter().map(|s| view(s)).collect())
        .collect();
    let capabilities = state
        .capabilities
        .iter()
        .zip(&profiles)
        .map(|(c, p)| ExplorerArchiveCapability {
            id: view(&c.id),
            label: view(&c.label),
            extension: view(&c.extension),
            extension_lower: view(&c.extension_lower),
            create: c.create,
            extract: c.extract,
            profiles: list(p),
            create_provider: view(&c.create_provider),
            extract_provider: view(&c.extract_provider),
            create_password: c.create_password,
            extract_password: c.extract_password,
        })
        .collect();
    let codes = effects
        .iter()
        .map(|e| match e {
            Effect::Publish => 0,
            Effect::Capabilities => 1,
            Effect::Start(_) => 2,
            Effect::Cancel(_) => 3,
            Effect::Selected(_) => 4,
            Effect::Finished(_) => 5,
        })
        .collect();
    let start_sources = effects
        .iter()
        .find_map(|e| {
            if let Effect::Start(r) = e {
                Some(r.sources.iter().map(|s| view(s)).collect())
            } else {
                None
            }
        })
        .unwrap_or_default();
    let remaining = if state.running && state.numbers.total > 0 {
        format!("{} / {}", state.numbers.done, state.numbers.total)
    } else {
        String::new()
    };
    Box::new(ExplorerArchiveSnapshot {
        state,
        effects,
        accepted,
        remaining,
        _profiles: profiles,
        capabilities,
        codes,
        start_sources,
    })
}
#[unsafe(no_mangle)]
pub extern "C" fn explorer_archive_new() -> *mut ExplorerArchive {
    catch_unwind(|| Box::into_raw(Box::new(ExplorerArchive(Archive::default()))))
        .unwrap_or(ptr::null_mut())
}
/// # Safety
/// Null or live state from new, freed once after all calls finish.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_archive_free(state: *mut ExplorerArchive) {
    if !state.is_null() {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            // SAFETY: caller transfers ownership back exactly once.
            drop(unsafe { Box::from_raw(state) });
        }));
    }
}
/// # Safety
/// Live exclusive state, readable inputs, separate writable output. See archive_core.h.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_archive_apply(
    state: *mut ExplorerArchive,
    operation: i32,
    input: *const ExplorerArchiveInput,
    out: *mut *mut ExplorerArchiveSnapshot,
) -> i32 {
    status(|| {
        if state.is_null() || input.is_null() || out.is_null() {
            return Err(1);
        }
        // Copy/validate every used input before any state mutation.
        // SAFETY: caller supplies live input and nested readable string/array ranges.
        let action = unsafe {
            let p = &*input;
            match operation {
                0 => Action::Read,
                1 => Action::Capabilities,
                2..=4 => Action::Extract {
                    path: text(&p.request.path)?,
                    lower_path: text(&p.lower_path)?,
                    filename: text(&p.filename)?,
                    lower_filename: text(&p.lower_filename)?,
                    destination: text(&p.request.destination)?,
                    current: text(&p.current)?,
                    mode: operation - 2,
                },
                5 => Action::Create {
                    sources: strings(&p.request.sources)?,
                    name: text(&p.request.path)?,
                    source_name: text(&p.filename)?,
                    current: text(&p.current)?,
                    format: text(&p.request.format)?,
                    profile: text(&p.request.profile)?,
                },
                6 => Action::Password(text(&p.text)?),
                7 => Action::Conflict(text(&p.text)?),
                8 => Action::CancelPassword,
                9 => Action::CancelConflict,
                10 => Action::CancelActive,
                11 => Action::Bound {
                    epoch: p.epoch,
                    id: p.id,
                },
                12 => Action::Progress {
                    id: p.id,
                    progress: Progress {
                        operation: text(&p.progress.operation)?,
                        phase: text(&p.progress.phase)?,
                        numbers: numbers(p.progress.numbers),
                        path: text(&p.progress.path)?,
                        name: text(&p.progress.name)?,
                        status: text(&p.progress.status)?,
                    },
                },
                13 => {
                    let result = result(&p.result)?;
                    let current = text(&p.current)?;
                    let (current, parent) = if p.qt_path_fallback {
                        (current, text(&p.parent)?)
                    } else {
                        let cwd = std::env::current_dir()
                            .unwrap_or_default()
                            .to_string_lossy()
                            .into_owned();
                        let current = if current.is_empty() {
                            current
                        } else {
                            crate::mime_apps::clean_path(&current)
                        };
                        (
                            current,
                            crate::runtime_paths::absolute_parent(&result.destination, &cwd),
                        )
                    };
                    Action::Finished {
                        id: p.id,
                        result,
                        current,
                        parent,
                        conflict_name: text(&p.conflict_name)?,
                    }
                }
                14 => Action::Failed {
                    id: p.id,
                    code: text(&p.result.error_code)?,
                    message: text(&p.result.error_message)?,
                },
                _ => return Err(1),
            }
        };
        // SAFETY: caller grants exclusive state access and separate writable output.
        unsafe {
            let state = &mut (*state).0;
            let output = state.apply(action);
            *out = Box::into_raw(snapshot(state.clone(), output.effects, output.accepted));
        }
        Ok(())
    })
}
/// # Safety
/// Snapshot live until every returned view expires.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_archive_view(
    input: *const ExplorerArchiveSnapshot,
) -> ExplorerArchiveView {
    let mut output = ExplorerArchiveView {
        request: 0,
        epoch: 0,
        revision: 0,
        running: false,
        password_prompt: false,
        conflict: false,
        occupied: false,
        accepted: false,
        numbers: numbers_view(&Numbers::default()),
        text: std::array::from_fn(|_| view("")),
        capabilities: ptr::null(),
        capability_count: 0,
        effects: ptr::null(),
        effect_count: 0,
        start: empty_request(),
        cancel_id: 0,
        completed_id: 0,
        selected: view(""),
        completed_operation: view(""),
        completed_ok: false,
        waiting_cancel: false,
        completed_result: empty_result(),
    };
    if input.is_null() {
        return output;
    }
    // SAFETY: caller retains the immutable snapshot through every view use.
    let input = unsafe { &*input };
    let s = &input.state;
    output.request = s.request;
    output.epoch = s.epoch;
    output.revision = s.revision;
    output.running = s.running;
    output.password_prompt = s.password_prompt;
    output.conflict = s.conflict;
    output.occupied = s.occupied();
    output.accepted = input.accepted;
    output.numbers = numbers_view(&s.numbers);
    let destination = if s.running || s.destination_result.is_empty() {
        &s.destination
    } else {
        &s.destination_result
    };
    output.text = [
        &s.file_name,
        &s.status,
        &s.error,
        destination,
        &s.destination_result,
        &s.phase,
        &s.current_path,
        &s.current_name,
        &s.operation,
        &s.workflow_state,
        &s.password_error,
        &s.conflict_destination,
        &s.conflict_name,
        &s.conflict_policy,
        &input.remaining,
        &s.destination,
    ]
    .map(|s| view(s));
    output.capabilities = input.capabilities.as_ptr();
    output.capability_count = input.capabilities.len();
    output.effects = input.codes.as_ptr();
    output.effect_count = input.codes.len();
    for effect in &input.effects {
        match effect {
            Effect::Start(r) => output.start = request_view(r, &input.start_sources),
            Effect::Cancel(id) => output.cancel_id = *id,
            Effect::Selected(path) => output.selected = view(path),
            Effect::Finished(c) => {
                output.completed_id = c.request;
                output.completed_operation = view(&c.operation);
                output.completed_ok = c.ok;
                output.waiting_cancel = c.waiting_cancel;
                output.completed_result = result_view(&c.result);
            }
            _ => {}
        }
    }
    output
}
/// # Safety
/// Null or live snapshot returned by apply; freed once after all views expire.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_archive_snapshot_free(input: *mut ExplorerArchiveSnapshot) {
    if !input.is_null() {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            // SAFETY: caller transfers snapshot ownership back exactly once.
            drop(unsafe { Box::from_raw(input) });
        }));
    }
}
/// # Safety
/// Live shared state, readable lowercase UTF-8 and separate writable output.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_archive_can_extract(
    state: *const ExplorerArchive,
    path: ExplorerCoreString,
    out: *mut bool,
) -> i32 {
    status(|| {
        if state.is_null() || out.is_null() {
            return Err(1);
        }
        // SAFETY: caller supplies live state, readable string and writable output.
        unsafe {
            let path = text(&path)?;
            *out = (*state).0.can_extract(&path);
        }
        Ok(())
    })
}
/// # Safety
/// Readable UTF-8 inputs, separate writable output, freed once with core_bytes_free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_archive_stem(
    name: ExplorerCoreString,
    lower: ExplorerCoreString,
    out: *mut ExplorerCoreBytes,
) -> i32 {
    status(|| {
        if out.is_null() {
            return Err(1);
        }
        // SAFETY: caller supplies readable input descriptors.
        let (name, lower) = unsafe { (text(&name)?, text(&lower)?) };
        let bytes = stem(&name, &lower).into_bytes().into_boxed_slice();
        let len = bytes.len();
        // SAFETY: output is separate/writable; ownership transfers once.
        unsafe {
            *out = ExplorerCoreBytes {
                data: Box::into_raw(bytes).cast::<u8>(),
                len,
            };
        }
        Ok(())
    })
}

unsafe fn qt_units(value: &ExplorerArchiveQtString) -> Result<&[u16], i32> {
    if value.len > isize::MAX as usize / size_of::<u16>()
        || (value.data.is_null() && value.len != 0)
    {
        return Err(1);
    }
    if value.len == 0 {
        Ok(&[])
    } else {
        // SAFETY: the exported contract requires a readable aligned UTF-16 range.
        Ok(unsafe { slice::from_raw_parts(value.data, value.len) })
    }
}
fn qt_buffer(value: Vec<u16>, out: *mut ExplorerArchiveQtBuffer) -> Result<(), i32> {
    if out.is_null() {
        return Err(1);
    }
    let value = value.into_boxed_slice();
    let len = value.len();
    // SAFETY: output is writable and ownership transfers to the matching free function.
    unsafe {
        *out = ExplorerArchiveQtBuffer {
            data: Box::into_raw(value).cast::<u16>(),
            len,
        };
    }
    Ok(())
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_archive_qt_file_name(
    path: ExplorerArchiveQtString,
    out: *mut ExplorerArchiveQtBuffer,
) -> i32 {
    status(|| {
        let path = unsafe { qt_units(&path)? };
        qt_buffer(qt_file_name(path), out)
    })
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_archive_qt_trimmed(
    value: ExplorerArchiveQtString,
    out: *mut ExplorerArchiveQtBuffer,
) -> i32 {
    status(|| {
        let value = unsafe { qt_units(&value)? };
        qt_buffer(qt_trimmed(value), out)
    })
}
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_archive_qt_buffer_free(value: ExplorerArchiveQtBuffer) {
    if !value.data.is_null() {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            let raw = ptr::slice_from_raw_parts_mut(value.data, value.len);
            // SAFETY: this exact allocation was transferred by qt_buffer.
            drop(unsafe { Box::from_raw(raw) });
        }));
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    fn parameters() -> ExplorerArchiveInput {
        // SAFETY: all fields are repr(C) scalars, nullable pointers, or descriptors;
        // all-zero is a valid empty input, including its booleans and doubles.
        unsafe { std::mem::zeroed() }
    }
    unsafe fn apply(
        state: *mut ExplorerArchive,
        operation: i32,
        p: &ExplorerArchiveInput,
    ) -> *mut ExplorerArchiveSnapshot {
        let mut snapshot = ptr::null_mut();
        // SAFETY: tests supply live state, readable inputs and separate writable output.
        assert_eq!(
            unsafe { explorer_archive_apply(state, operation, p, &mut snapshot) },
            0
        );
        snapshot
    }
    #[test]
    fn owned_start_snapshots_survive_state_mutation_destruction_and_input_release() {
        // SAFETY: owned handles and output buffers are freed once; views remain live through use.
        unsafe {
            let state = explorer_archive_new();
            let mut p = parameters();
            let source_name = String::from("/写真/one");
            let sources = [view(&source_name)];
            p.request.sources = list(&sources);
            p.request.path = view("写真");
            p.request.format = view("zip");
            p.current = view("/tmp");
            let first = apply(state, 5, &p);
            drop(source_name);
            let mut p = parameters();
            p.epoch = explorer_archive_view(first).epoch;
            p.id = 100;
            let bound = apply(state, 11, &p);
            explorer_archive_snapshot_free(bound);
            explorer_archive_free(state);
            let saved = explorer_archive_view(first);
            assert_eq!(text(&saved.start.path).unwrap(), "/tmp/写真");
            assert_eq!(text(&*saved.start.sources.items).unwrap(), "/写真/one");
            assert_eq!(saved.effect_count, 2);
            assert_eq!(*saved.effects, 0);
            explorer_archive_snapshot_free(first);
        }
    }
    #[test]
    fn malformed_abi_descriptors_are_rejected_without_state_changes_or_output_writes() {
        // SAFETY: malformed/null inputs are intentionally rejected before dereference;
        // non-null ranges and owned handles stay live through their calls.
        unsafe {
            let state = explorer_archive_new();
            let mut p = parameters();
            let bad = [255];
            p.request.path = ExplorerCoreString {
                data: bad.as_ptr(),
                len: 1,
            };
            let mut out = ptr::null_mut();
            assert_eq!(explorer_archive_apply(state, 5, &p, &mut out), 1);
            p = parameters();
            p.request.sources = ExplorerCoreStringList {
                items: ptr::null(),
                len: 1,
            };
            assert_eq!(explorer_archive_apply(state, 5, &p, &mut out), 1);
            p = parameters();
            p.result.capability_count = 1;
            assert_eq!(explorer_archive_apply(state, 13, &p, &mut out), 1);
            p = parameters();
            assert_eq!(explorer_archive_apply(state, 99, &p, &mut out), 1);
            assert_eq!(explorer_archive_apply(state, 1, &p, ptr::null_mut()), 1);
            assert_eq!(explorer_archive_apply(ptr::null_mut(), 1, &p, &mut out), 1);
            assert!(out.is_null());
            let snapshot = apply(state, 0, &p);
            let saved = explorer_archive_view(snapshot);
            assert!(!saved.running);
            assert_eq!(saved.epoch, 0);
            assert_eq!(saved.revision, 0);
            explorer_archive_snapshot_free(snapshot);
            explorer_archive_free(state);
            let mut bytes = ExplorerCoreBytes {
                data: ptr::null_mut(),
                len: 0,
            };
            assert_eq!(
                explorer_archive_stem(view("写真.TGZ"), view("写真.tgz"), &mut bytes),
                0
            );
            assert_eq!(
                text(&ExplorerCoreString {
                    data: bytes.data,
                    len: bytes.len
                })
                .unwrap(),
                "写真"
            );
            crate::explorer_core_bytes_free(bytes);
        }
    }
    #[test]
    fn typed_progress_preserves_large_counters_and_ieee_values() {
        // SAFETY: all input descriptors are readable and snapshots/handles live through view use.
        unsafe {
            let state = explorer_archive_new();
            let mut p = parameters();
            p.request.path = view("/tmp/a.zip");
            p.request.destination = view("/tmp/out");
            p.filename = view("a.zip");
            let start = apply(state, 4, &p);
            let epoch = explorer_archive_view(start).epoch;
            explorer_archive_snapshot_free(start);
            let mut p = parameters();
            p.epoch = epoch;
            p.id = 1;
            explorer_archive_snapshot_free(apply(state, 11, &p));
            p.progress.numbers.bytes_done = i64::MAX;
            p.progress.numbers.bytes_total = i64::MAX - 1;
            p.progress.numbers.progress = f64::NAN;
            p.progress.numbers.total = 3;
            p.progress.numbers.done = 2;
            let progress = apply(state, 12, &p);
            let saved = explorer_archive_view(progress);
            assert_eq!(saved.numbers.bytes_done, i64::MAX);
            assert!(saved.numbers.progress.is_nan());
            assert_eq!(text(&saved.text[14]).unwrap(), "2 / 3");
            explorer_archive_snapshot_free(progress);
            explorer_archive_free(state);
        }
    }
}
