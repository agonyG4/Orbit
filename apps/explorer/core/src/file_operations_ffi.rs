//! Typed, synchronous file-operation policy boundary with owned callback snapshots.
#![deny(unsafe_op_in_unsafe_fn)]
use crate::file_operations::{Action, Effect, Item, Probe, Request, ResultData, State};
use crate::{ExplorerCoreString, ExplorerCoreStringList};
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::rc::Rc;
use std::{ptr, slice, str};
#[repr(C)]
pub struct ExplorerFileItem {
    source: ExplorerCoreString,
    target: ExplorerCoreString,
    status: ExplorerCoreString,
    code: ExplorerCoreString,
    error: ExplorerCoreString,
}
#[repr(C)]
pub struct ExplorerFileResult {
    id: u64,
    ok: bool,
    mode: ExplorerCoreString,
    destination: ExplorerCoreString,
    done: i32,
    total: i32,
    percent: i32,
    code: ExplorerCoreString,
    error: ExplorerCoreString,
    state: ExplorerCoreString,
    items: *const ExplorerFileItem,
    item_count: usize,
}
#[repr(C)]
pub struct ExplorerFileRequest {
    sources: ExplorerCoreStringList,
    destination: ExplorerCoreString,
    mode: ExplorerCoreString,
    policy: ExplorerCoreString,
    rename: ExplorerCoreString,
    progress_mode: ExplorerCoreString,
}
#[repr(C)]
pub struct ExplorerFileProbe {
    name: ExplorerCoreString,
    exists: bool,
}
#[repr(C)]
pub struct ExplorerFileOpsInput {
    id: u64,
    epoch: u64,
    paths: ExplorerCoreStringList,
    text: ExplorerCoreString,
    destination: ExplorerCoreString,
    mode: ExplorerCoreString,
    policy: ExplorerCoreString,
    probes: *const ExplorerFileProbe,
    probe_count: usize,
    done: i32,
    total: i32,
    percent: i32,
    result: ExplorerFileResult,
}
#[repr(C)]
pub struct ExplorerFileOpsView {
    epoch: u64,
    clipboard_revision: u64,
    request_id: u64,
    accepted: bool,
    running: bool,
    conflict_visible: bool,
    progress: f64,
    percent: i32,
    done: i32,
    total: i32,
    text: [ExplorerCoreString; 8],
    clipboard: ExplorerCoreStringList,
    conflicts: ExplorerCoreStringList,
    items: *const ExplorerFileItem,
    item_count: usize,
    effects: *const i32,
    effect_count: usize,
    request: ExplorerFileRequest,
    cancel_id: u64,
    image_destination: ExplorerCoreString,
    completed: ExplorerFileResult,
}
pub struct ExplorerFileOps(State, Projections);
pub struct ExplorerFileOpsSnapshot {
    state: State,
    effects: Vec<Effect>,
    accepted: bool,
    codes: Vec<i32>,
    clipboard: Rc<Projection<String, ExplorerCoreString>>,
    conflicts: Rc<Projection<String, ExplorerCoreString>>,
    items: Rc<Projection<Item, ExplorerFileItem>>,
    request_sources: Vec<ExplorerCoreString>,
    completed_items: Vec<ExplorerFileItem>,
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
fn list(s: &[ExplorerCoreString]) -> ExplorerCoreStringList {
    ExplorerCoreStringList {
        items: s.as_ptr(),
        len: s.len(),
    }
}
unsafe fn array<'a, T>(p: *const T, len: usize) -> Result<&'a [T], i32> {
    if len > isize::MAX as usize / size_of::<T>() || (p.is_null() && len != 0) {
        return Err(1);
    }
    if len == 0 {
        Ok(&[])
    } else {
        // SAFETY: caller supplies this readable aligned range for the call.
        Ok(unsafe { slice::from_raw_parts(p, len) })
    }
}
unsafe fn text(s: &ExplorerCoreString) -> Result<String, i32> {
    // SAFETY: calling export requires readable bytes throughout this call.
    str::from_utf8(unsafe { array(s.data, s.len) }?)
        .map(str::to_owned)
        .map_err(|_| 1)
}
unsafe fn strings(s: &ExplorerCoreStringList) -> Result<Vec<String>, i32> {
    // SAFETY: caller supplies readable descriptors and their nested UTF-8 ranges.
    unsafe { array(s.items, s.len)? }
        .iter()
        .map(|s| unsafe { text(s) })
        .collect()
}
unsafe fn result(r: &ExplorerFileResult) -> Result<ResultData, i32> {
    // SAFETY: caller supplies readable strings, item array and nested UTF-8 descriptors.
    unsafe {
        Ok(ResultData {
            id: r.id,
            ok: r.ok,
            mode: text(&r.mode)?,
            destination: text(&r.destination)?,
            done: r.done,
            total: r.total,
            percent: r.percent,
            code: text(&r.code)?,
            error: text(&r.error)?,
            state: text(&r.state)?,
            items: array(r.items, r.item_count)?
                .iter()
                .map(|i| {
                    Ok(Item {
                        source: text(&i.source)?,
                        target: text(&i.target)?,
                        status: text(&i.status)?,
                        code: text(&i.code)?,
                        error: text(&i.error)?,
                    })
                })
                .collect::<Result<Vec<_>, i32>>()?
                .into(),
        })
    }
}
fn item_view(i: &Item) -> ExplorerFileItem {
    ExplorerFileItem {
        source: view(&i.source),
        target: view(&i.target),
        status: view(&i.status),
        code: view(&i.code),
        error: view(&i.error),
    }
}
fn result_view(r: &ResultData, items: &[ExplorerFileItem]) -> ExplorerFileResult {
    ExplorerFileResult {
        id: r.id,
        ok: r.ok,
        mode: view(&r.mode),
        destination: view(&r.destination),
        done: r.done,
        total: r.total,
        percent: r.percent,
        code: view(&r.code),
        error: view(&r.error),
        state: view(&r.state),
        items: items.as_ptr(),
        item_count: items.len(),
    }
}
fn empty_request() -> ExplorerFileRequest {
    ExplorerFileRequest {
        sources: list(&[]),
        destination: view(""),
        mode: view(""),
        policy: view(""),
        rename: view(""),
        progress_mode: view("items"),
    }
}
fn request_view(r: &Request, sources: &[ExplorerCoreString]) -> ExplorerFileRequest {
    ExplorerFileRequest {
        sources: list(sources),
        destination: view(&r.destination),
        mode: view(&r.mode),
        policy: view(&r.policy),
        rename: view(&r.rename),
        progress_mode: view("items"),
    }
}
// Share unchanged collections and their descriptor arrays between progress snapshots.
// Copy-on-write in the policy keeps every earlier snapshot immutable.
struct Projection<T, V> {
    data: Rc<Vec<T>>,
    views: Vec<V>,
}
fn projection<T, V>(data: &Rc<Vec<T>>, convert: impl Fn(&T) -> V) -> Rc<Projection<T, V>> {
    Rc::new(Projection {
        views: data.iter().map(convert).collect(),
        data: data.clone(),
    })
}
fn refresh<T, V>(cache: &mut Rc<Projection<T, V>>, data: &Rc<Vec<T>>, convert: impl Fn(&T) -> V) {
    if !Rc::ptr_eq(&cache.data, data) {
        *cache = projection(data, convert);
    }
}
struct Projections {
    clipboard: Rc<Projection<String, ExplorerCoreString>>,
    conflicts: Rc<Projection<String, ExplorerCoreString>>,
    items: Rc<Projection<Item, ExplorerFileItem>>,
}
impl Projections {
    fn new(s: &State) -> Self {
        Self {
            clipboard: projection(&s.clipboard, |s| view(s)),
            conflicts: projection(&s.conflicts, |s| view(s)),
            items: projection(&s.items, item_view),
        }
    }
}
fn snapshot(
    state: State,
    effects: Vec<Effect>,
    accepted: bool,
    cache: &mut Projections,
) -> Box<ExplorerFileOpsSnapshot> {
    refresh(&mut cache.clipboard, &state.clipboard, |s| view(s));
    refresh(&mut cache.conflicts, &state.conflicts, |s| view(s));
    refresh(&mut cache.items, &state.items, item_view);
    let clipboard = cache.clipboard.clone();
    let conflicts = cache.conflicts.clone();
    let items = cache.items.clone();
    let codes = effects
        .iter()
        .map(|e| match e {
            Effect::ClipboardChanged => 0,
            Effect::SyncClipboard => 1,
            Effect::StateChanged => 2,
            Effect::ConflictChanged => 3,
            Effect::ReadClipboard(_) => 4,
            Effect::Probe(_) => 5,
            Effect::Start(_) => 6,
            Effect::Cancel(_) => 7,
            Effect::Image(_) => 8,
            Effect::Finished(_) => 9,
        })
        .collect();
    let request_sources = effects
        .iter()
        .find_map(|e| match e {
            Effect::ReadClipboard(r) | Effect::Probe(r) | Effect::Start(r) => {
                Some(r.sources.iter().map(|s| view(s)).collect())
            }
            _ => None,
        })
        .unwrap_or_default();
    let completed_items = effects
        .iter()
        .find_map(|e| {
            if let Effect::Finished(r) = e {
                Some(r.items.iter().map(item_view).collect())
            } else {
                None
            }
        })
        .unwrap_or_default();
    Box::new(ExplorerFileOpsSnapshot {
        state,
        effects,
        accepted,
        codes,
        clipboard,
        conflicts,
        items,
        request_sources,
        completed_items,
    })
}
#[unsafe(no_mangle)]
pub extern "C" fn explorer_file_ops_new(has_clipboard: bool) -> *mut ExplorerFileOps {
    catch_unwind(|| {
        let state = State::new(has_clipboard);
        let projections = Projections::new(&state);
        Box::into_raw(Box::new(ExplorerFileOps(state, projections)))
    })
    .unwrap_or(ptr::null_mut())
}
/// # Safety
/// Null or live returned state; free exactly once after calls finish.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_file_ops_free(state: *mut ExplorerFileOps) {
    if !state.is_null() {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            // SAFETY: caller transfers ownership back exactly once.
            drop(unsafe { Box::from_raw(state) });
        }));
    }
}
/// # Safety
/// Live exclusive state, readable input ranges and separate writable output. See file_operations_core.h.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_file_ops_apply(
    state: *mut ExplorerFileOps,
    operation: i32,
    input: *const ExplorerFileOpsInput,
    out: *mut *mut ExplorerFileOpsSnapshot,
) -> i32 {
    status(|| {
        if state.is_null() || input.is_null() || out.is_null() {
            return Err(1);
        }
        // SAFETY: caller supplies live input and readable used string/array ranges.
        let action = unsafe {
            let p = &*input;
            match operation {
                0 => Action::Read,
                1 => Action::Selection(strings(&p.paths)?),
                2 => Action::Copy,
                3 => Action::Cut,
                4 => Action::Paste {
                    destination: text(&p.destination)?,
                    policy: text(&p.policy)?,
                },
                5 => Action::Transfer {
                    sources: strings(&p.paths)?,
                    destination: text(&p.destination)?,
                    mode: text(&p.mode)?,
                    policy: text(&p.policy)?,
                },
                6 => Action::ClipboardRead {
                    epoch: p.epoch,
                    files: strings(&p.paths)?,
                },
                7 => Action::Probed {
                    epoch: p.epoch,
                    rows: array(p.probes, p.probe_count)?
                        .iter()
                        .map(|r| {
                            Ok(Probe {
                                name: text(&r.name)?,
                                exists: r.exists,
                            })
                        })
                        .collect::<Result<_, i32>>()?,
                },
                8 => Action::Bound {
                    epoch: p.epoch,
                    id: p.id,
                },
                9 => Action::Cancel,
                10 => Action::Rename(text(&p.text)?),
                11 => Action::Resolve(text(&p.text)?),
                12 => Action::CancelConflict,
                13 => Action::Progress {
                    id: p.id,
                    done: p.done,
                    total: p.total,
                    percent: p.percent,
                    name: text(&p.text)?,
                },
                14 => Action::Finished {
                    id: p.id,
                    result: result(&p.result)?,
                },
                15 => Action::Failed {
                    id: p.id,
                    message: text(&p.text)?,
                },
                16 => Action::ProbeFilesystem { epoch: p.epoch },
                _ => return Err(1),
            }
        };
        // SAFETY: caller grants exclusive state access and a separate writable output.
        unsafe {
            let ExplorerFileOps(state, cache) = &mut *state;
            let output = state.apply(action);
            *out = Box::into_raw(snapshot(
                state.clone(),
                output.effects,
                output.accepted,
                cache,
            ));
        }
        Ok(())
    })
}
/// # Safety
/// Snapshot live until every use of its returned borrowed views finishes.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_file_ops_view(
    input: *const ExplorerFileOpsSnapshot,
) -> ExplorerFileOpsView {
    let empty_result = ExplorerFileResult {
        id: 0,
        ok: false,
        mode: view(""),
        destination: view(""),
        done: 0,
        total: 0,
        percent: 0,
        code: view(""),
        error: view(""),
        state: view(""),
        items: ptr::null(),
        item_count: 0,
    };
    let mut output = ExplorerFileOpsView {
        epoch: 0,
        clipboard_revision: 0,
        request_id: 0,
        accepted: false,
        running: false,
        conflict_visible: false,
        progress: 0.,
        percent: 0,
        done: 0,
        total: 0,
        text: std::array::from_fn(|_| view("")),
        clipboard: list(&[]),
        conflicts: list(&[]),
        items: ptr::null(),
        item_count: 0,
        effects: ptr::null(),
        effect_count: 0,
        request: empty_request(),
        cancel_id: 0,
        image_destination: view(""),
        completed: empty_result,
    };
    if input.is_null() {
        return output;
    }
    // SAFETY: caller retains the immutable snapshot throughout every view use.
    let input = unsafe { &*input };
    let s = &input.state;
    output.epoch = s.epoch;
    output.clipboard_revision = s.clipboard_revision;
    output.request_id = s.request;
    output.accepted = input.accepted;
    output.running = s.running;
    output.conflict_visible = s.conflict_visible;
    output.progress = s.progress;
    output.percent = s.percent;
    output.done = s.done;
    output.total = s.total;
    output.text = [
        &s.clipboard_mode,
        &s.filename,
        &s.status,
        &s.error,
        &s.destination,
        &s.mode,
        &s.operation_state,
        &s.rename,
    ]
    .map(|s| view(s));
    output.clipboard = list(&input.clipboard.views);
    output.conflicts = list(&input.conflicts.views);
    output.items = input.items.views.as_ptr();
    output.item_count = input.items.views.len();
    output.effects = input.codes.as_ptr();
    output.effect_count = input.codes.len();
    for effect in &input.effects {
        match effect {
            Effect::ReadClipboard(r) | Effect::Probe(r) | Effect::Start(r) => {
                output.request = request_view(r, &input.request_sources)
            }
            Effect::Cancel(id) => output.cancel_id = *id,
            Effect::Image(path) => output.image_destination = view(path),
            Effect::Finished(r) => output.completed = result_view(r, &input.completed_items),
            _ => {}
        }
    }
    output
}
/// # Safety
/// Null or owned returned snapshot; free once after all borrowed views expire.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_file_ops_snapshot_free(input: *mut ExplorerFileOpsSnapshot) {
    if !input.is_null() {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            // SAFETY: caller transfers ownership back exactly once.
            drop(unsafe { Box::from_raw(input) });
        }));
    }
}
/// # Safety
/// Live shared state, readable UTF-8 input and separate writable output.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_file_ops_cut_query(
    state: *const ExplorerFileOps,
    input: ExplorerCoreString,
    by_name: bool,
    out: *mut bool,
) -> i32 {
    status(|| {
        if state.is_null() || out.is_null() {
            return Err(1);
        }
        // SAFETY: caller supplies live state, readable input and separate writable output.
        unsafe {
            let input = text(&input)?;
            *out = (*state).0.cut_query(&input, by_name);
        }
        Ok(())
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    fn parameters() -> ExplorerFileOpsInput {
        // SAFETY: repr(C) descriptor/scalar fields have valid all-zero representations.
        unsafe { std::mem::zeroed() }
    }
    unsafe fn apply(
        state: *mut ExplorerFileOps,
        op: i32,
        input: &ExplorerFileOpsInput,
    ) -> *mut ExplorerFileOpsSnapshot {
        let mut snapshot = ptr::null_mut();
        // SAFETY: test supplies live state, readable descriptors and separate writable output.
        assert_eq!(
            unsafe { explorer_file_ops_apply(state, op, input, &mut snapshot) },
            0
        );
        snapshot
    }
    #[test]
    fn progress_reuses_unchanged_views_and_copy_on_write_preserves_older_clipboards() {
        // SAFETY: every input and owned snapshot remains live until its last view use.
        unsafe {
            let state = explorer_file_ops_new(false);
            let paths: Vec<_> = (0..1000).map(|i| format!("/fixture/写真{i}")).collect();
            let path_views: Vec<_> = paths.iter().map(|s| view(s)).collect();
            let mut p = parameters();
            p.paths = list(&path_views);
            explorer_file_ops_snapshot_free(apply(state, 1, &p));
            let old = apply(state, 3, &parameters());
            let saved = explorer_file_ops_view(old);
            let source = [view("/fixture/写真0")];
            p = parameters();
            p.paths = list(&source);
            p.destination = view("/out");
            p.mode = view("move");
            let start = apply(state, 5, &p);
            let epoch = explorer_file_ops_view(start).epoch;
            explorer_file_ops_snapshot_free(start);
            let probes = [ExplorerFileProbe {
                name: view("写真0"),
                exists: false,
            }];
            p = parameters();
            p.epoch = epoch;
            p.probes = probes.as_ptr();
            p.probe_count = 1;
            explorer_file_ops_snapshot_free(apply(state, 7, &p));
            p = parameters();
            p.epoch = epoch;
            p.id = 1;
            explorer_file_ops_snapshot_free(apply(state, 8, &p));
            for percent in [10, 50, 90] {
                p = parameters();
                p.id = 1;
                p.percent = percent;
                let progress = apply(state, 13, &p);
                assert_eq!(
                    explorer_file_ops_view(progress).clipboard.items,
                    saved.clipboard.items
                );
                explorer_file_ops_snapshot_free(progress);
            }
            let next = [view("/next")];
            p = parameters();
            p.paths = list(&next);
            explorer_file_ops_snapshot_free(apply(state, 1, &p));
            explorer_file_ops_snapshot_free(apply(state, 3, &parameters()));
            explorer_file_ops_free(state);
            assert_eq!(saved.clipboard.len, 1000);
            assert_eq!(text(&*saved.clipboard.items).unwrap(), "/fixture/写真0");
            explorer_file_ops_snapshot_free(old);
        }
    }
    #[test]
    fn snapshots_own_utf8_requests_after_state_and_source_release() {
        // SAFETY: handles are freed once; input and borrowed output ranges remain live through use.
        unsafe {
            let state = explorer_file_ops_new(false);
            let path = String::from("/写真/one");
            let sources = [view(&path)];
            let mut p = parameters();
            p.paths = list(&sources);
            p.destination = view("/out");
            p.mode = view("move");
            p.policy = view("keep-both");
            let snapshot = apply(state, 5, &p);
            drop(path);
            let saved = explorer_file_ops_view(snapshot);
            assert_eq!(saved.request.sources.len, 1);
            let mut p = parameters();
            p.epoch = saved.epoch;
            let probes = [ExplorerFileProbe {
                name: view("one"),
                exists: false,
            }];
            p.probes = probes.as_ptr();
            p.probe_count = probes.len();
            explorer_file_ops_snapshot_free(apply(state, 7, &p));
            explorer_file_ops_free(state);
            assert_eq!(text(&*saved.request.sources.items).unwrap(), "/写真/one");
            assert_eq!(text(&saved.request.destination).unwrap(), "/out");
            explorer_file_ops_snapshot_free(snapshot);
        }
    }
    #[test]
    fn malformed_descriptors_and_null_outputs_do_not_mutate_or_allocate() {
        // SAFETY: intentionally malformed/null descriptors are rejected; live buffers and state remain valid.
        unsafe {
            let state = explorer_file_ops_new(false);
            let mut output = ptr::null_mut();
            let mut p = parameters();
            let bad = [255];
            p.destination = ExplorerCoreString {
                data: bad.as_ptr(),
                len: 1,
            };
            assert_eq!(explorer_file_ops_apply(state, 5, &p, &mut output), 1);
            p = parameters();
            p.paths = ExplorerCoreStringList {
                items: ptr::null(),
                len: 1,
            };
            assert_eq!(explorer_file_ops_apply(state, 1, &p, &mut output), 1);
            p = parameters();
            p.result.item_count = 1;
            assert_eq!(explorer_file_ops_apply(state, 14, &p, &mut output), 1);
            p = parameters();
            p.probe_count = 1;
            assert_eq!(explorer_file_ops_apply(state, 7, &p, &mut output), 1);
            p = parameters();
            assert_eq!(explorer_file_ops_apply(state, 99, &p, &mut output), 1);
            assert_eq!(explorer_file_ops_apply(state, 5, &p, ptr::null_mut()), 1);
            assert_eq!(
                explorer_file_ops_apply(ptr::null_mut(), 0, &p, &mut output),
                1
            );
            assert!(output.is_null());
            let snapshot = apply(state, 0, &p);
            let saved = explorer_file_ops_view(snapshot);
            assert_eq!(saved.epoch, 0);
            assert!(!saved.running);
            explorer_file_ops_snapshot_free(snapshot);
            explorer_file_ops_free(state);
        }
    }
    #[test]
    fn clipboard_queries_and_owned_terminal_items_preserve_exact_typed_values() {
        // SAFETY: all handles and input/output ranges remain live through use and are freed once.
        unsafe {
            let state = explorer_file_ops_new(false);
            let mut p = parameters();
            let sources = [view("/写真/../a")];
            p.paths = list(&sources);
            explorer_file_ops_snapshot_free(apply(state, 1, &p));
            explorer_file_ops_snapshot_free(apply(state, 3, &parameters()));
            let mut answer = false;
            assert_eq!(
                explorer_file_ops_cut_query(state, view("/a"), false, &mut answer),
                0
            );
            assert!(answer);
            assert_eq!(
                explorer_file_ops_cut_query(state, view("a"), true, &mut answer),
                0
            );
            assert!(answer);
            let mut p = parameters();
            p.destination = view("/out");
            p.policy = view("overwrite");
            let paste = apply(state, 4, &p);
            let epoch = explorer_file_ops_view(paste).epoch;
            explorer_file_ops_snapshot_free(paste);
            let rows = [ExplorerFileProbe {
                name: view("a"),
                exists: false,
            }];
            let mut p = parameters();
            p.epoch = epoch;
            p.probes = rows.as_ptr();
            p.probe_count = 1;
            explorer_file_ops_snapshot_free(apply(state, 7, &p));
            p = parameters();
            p.epoch = epoch;
            p.id = 5;
            explorer_file_ops_snapshot_free(apply(state, 8, &p));
            p = parameters();
            p.id = 5;
            p.result.id = 5;
            p.result.ok = true;
            p.result.percent = 50;
            p.result.state = view("partial-success");
            let items = [ExplorerFileItem {
                source: view("/a"),
                target: view("/out/写真"),
                status: view("moved"),
                code: view(""),
                error: view(""),
            }];
            p.result.items = items.as_ptr();
            p.result.item_count = 1;
            let result = apply(state, 14, &p);
            explorer_file_ops_free(state);
            let saved = explorer_file_ops_view(result);
            assert!(!saved.running);
            assert_eq!(saved.clipboard.len, 0);
            assert_eq!(saved.completed.percent, 50);
            assert_eq!(text(&(*saved.completed.items).target).unwrap(), "/out/写真");
            explorer_file_ops_snapshot_free(result);
        }
    }
}
