//! Backend command and persistent worker wire protocol.
use crate::{ExplorerCoreString, ExplorerCoreStringList};
use serde_json::{Value, json};
use std::{
    collections::{HashMap, VecDeque},
    ptr, slice, str,
};

const STREAM: u8 = 1;
const COMPLETED: u8 = 2;
const FAILED: u8 = 3;
const LIMIT: u8 = 4;
const PROTOCOL_ERROR: u8 = 5;

fn backend_program(configured: &[u16], application_dir: &[u16], worker: bool) -> Vec<u16> {
    if !configured.is_empty() {
        return configured.to_vec();
    }
    let application_dir = String::from_utf16_lossy(application_dir);
    let candidates = [
        "../libexec/explorer_backend",
        "../libexec/astrea/explorer_backend",
        "explorer_backend",
    ]
    .map(|name| crate::mime_apps::join_path(&application_dir, name));
    let chosen = candidates
        .iter()
        .find(|path| std::fs::metadata(path).is_ok_and(|metadata| !worker || metadata.is_file()))
        .unwrap_or(if worker {
            &candidates[2]
        } else {
            &candidates[0]
        });
    crate::mime_apps::clean_path(chosen)
        .encode_utf16()
        .collect()
}

pub struct BackendProgram(Vec<u16>);

/// # Safety
/// Both UTF-16 ranges are readable for the call. Free the owned result once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_resolve_program(
    configured: crate::directory_index_ffi::ExplorerDirectoryKey,
    application_dir: crate::directory_index_ffi::ExplorerDirectoryKey,
    worker: bool,
) -> *mut BackendProgram {
    std::panic::catch_unwind(|| {
        let Ok(configured) = (unsafe { configured.units() }) else {
            return ptr::null_mut();
        };
        let Ok(application_dir) = (unsafe { application_dir.units() }) else {
            return ptr::null_mut();
        };
        Box::into_raw(Box::new(BackendProgram(backend_program(
            configured,
            application_dir,
            worker,
        ))))
    })
    .unwrap_or(ptr::null_mut())
}

/// # Safety
/// Program must be live. The returned path borrows it until free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_program_view(
    program: &BackendProgram,
) -> crate::directory_index_ffi::ExplorerDirectoryKey {
    crate::directory_index_ffi::ExplorerDirectoryKey {
        data: program.0.as_ptr(),
        len: program.0.len(),
    }
}

/// # Safety
/// Program is null or an owned live allocation consumed exactly once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_program_free(program: *mut BackendProgram) {
    if !program.is_null() {
        drop(unsafe { Box::from_raw(program) });
    }
}

#[derive(Default)]
pub struct Worker {
    buffer: Vec<u8>,
    start: usize,
    scanned: usize,
    pending: HashMap<u64, Pending>,
}

/// Request lifecycle decisions shared by the Qt transports.
#[derive(Default)]
pub struct RequestLifecycle {
    requests: HashMap<u64, LifecycleState>,
    waiting: VecDeque<u64>,
}

/// Per-transport request IDs shared by the Qt process transports.
pub struct RequestIdAllocator {
    next: u64,
}

impl Default for RequestIdAllocator {
    fn default() -> Self {
        Self { next: 1 }
    }
}

impl RequestIdAllocator {
    fn allocate(&mut self) -> u64 {
        let id = self.next;
        self.next = self.next.wrapping_add(1);
        if self.next == 0 {
            self.next = 1;
        }
        id
    }
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum LifecycleState {
    Queued,
    Running,
    Cancelling,
    TerminalPublished,
}

#[repr(C)]
pub enum ProcessOutcome {
    Success = 0,
    Crashed = 1,
    NonZeroExit = 2,
}

#[repr(C)]
#[derive(Clone, Copy, PartialEq, Eq)]
pub enum TerminalCause {
    Completed = 0,
    Cancelled = 1,
    TimedOut = 2,
    ProcessCrashed = 3,
    OutputLimit = 4,
    ProcessExit = 5,
    ProcessError = 6,
    LineLimit = 7,
    ProtocolFailure = 8,
    WorkerStartFailure = 9,
    WorkerCrashed = 10,
    Shutdown = 11,
    InputLimit = 12,
}

#[repr(C)]
pub struct TerminalErrorView {
    code: ExplorerCoreString,
    message: ExplorerCoreString,
}

/// Bounded capture decision for bytes drained from a child process channel.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct OutputCaptureDecision {
    pub retained_bytes: u64,
    pub exceeded_limit: bool,
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_backend_output_capture_decision(
    current_bytes: u64,
    incoming_bytes: u64,
    limit_bytes: u64,
) -> OutputCaptureDecision {
    if limit_bytes == 0 {
        return OutputCaptureDecision {
            retained_bytes: incoming_bytes,
            exceeded_limit: false,
        };
    }

    let remaining = limit_bytes.saturating_sub(current_bytes);
    OutputCaptureDecision {
        retained_bytes: incoming_bytes.min(remaining),
        exceeded_limit: incoming_bytes > remaining,
    }
}

pub(crate) fn terminal_error(cause: TerminalCause, persistent: bool) -> TerminalErrorView {
    let (code, message) = match cause {
        TerminalCause::Cancelled => ("cancelled", "request cancelled"),
        TerminalCause::TimedOut if persistent => {
            ("timeout", "persistent backend request timed out")
        }
        TerminalCause::TimedOut => ("timeout", "backend request timed out after %1 ms"),
        TerminalCause::ProcessCrashed => ("process_crashed", "backend process crashed"),
        TerminalCause::ProcessExit => ("backend_exit", "backend exited with code %1: %2"),
        TerminalCause::ProcessError => ("process_error", ""),
        TerminalCause::OutputLimit => ("output_limit_exceeded", "%1 exceeded configured limit"),
        TerminalCause::LineLimit => (
            "output_limit_exceeded",
            "worker response exceeded line limit",
        ),
        TerminalCause::ProtocolFailure => ("protocol_error", "invalid persistent worker response"),
        TerminalCause::WorkerStartFailure => ("worker_start_failed", ""),
        TerminalCause::WorkerCrashed => ("worker_crashed", "backend worker exited unexpectedly"),
        TerminalCause::Shutdown => ("worker_shutdown", "backend worker shut down"),
        TerminalCause::InputLimit => (
            "input_limit_exceeded",
            "backend stdin payload exceeded the configured limit",
        ),
        TerminalCause::Completed => ("", ""),
    };
    TerminalErrorView {
        code: view(code.as_bytes()),
        message: view(message.as_bytes()),
    }
}

#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum TerminalDecision {
    Ignore = 0,
    Publish = 1,
    PublishAndCancel = 2,
}

impl RequestLifecycle {
    fn begin(&mut self, id: u64) -> bool {
        if self.requests.contains_key(&id) {
            return false;
        }
        self.requests.insert(id, LifecycleState::Running);
        true
    }

    fn queue(&mut self, id: u64) -> bool {
        if self.requests.contains_key(&id) {
            return false;
        }
        self.requests.insert(id, LifecycleState::Queued);
        self.waiting.push_back(id);
        true
    }

    fn take_queued(&mut self) -> Option<u64> {
        while let Some(id) = self.waiting.pop_front() {
            if self.requests.get(&id) == Some(&LifecycleState::Queued) {
                self.requests.insert(id, LifecycleState::Running);
                return Some(id);
            }
        }
        None
    }

    fn terminal(&mut self, id: u64, cause: TerminalCause) -> TerminalDecision {
        match self.requests.get_mut(&id) {
            Some(state @ (LifecycleState::Queued | LifecycleState::Running)) => {
                let cancel = matches!(
                    cause,
                    TerminalCause::Cancelled
                        | TerminalCause::TimedOut
                        | TerminalCause::ProcessCrashed
                        | TerminalCause::ProcessExit
                        | TerminalCause::ProcessError
                        | TerminalCause::OutputLimit
                );
                *state = if cancel {
                    LifecycleState::Cancelling
                } else {
                    LifecycleState::TerminalPublished
                };
                if cancel {
                    TerminalDecision::PublishAndCancel
                } else {
                    TerminalDecision::Publish
                }
            }
            _ => TerminalDecision::Ignore,
        }
    }

    fn is_cancelling(&self, id: u64) -> bool {
        self.requests.get(&id) == Some(&LifecycleState::Cancelling)
    }

    fn finish(&mut self, id: u64) -> bool {
        let removed = self.requests.remove(&id).is_some();
        if removed {
            self.waiting.retain(|queued| *queued != id);
        }
        removed
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_backend_lifecycle_new() -> *mut RequestLifecycle {
    Box::into_raw(Box::new(RequestLifecycle::default()))
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_backend_request_id_allocator_new() -> *mut RequestIdAllocator {
    Box::into_raw(Box::new(RequestIdAllocator::default()))
}

/// # Safety
/// Allocator is live and exclusively accessed by its owning Qt thread.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_request_id_allocate(
    allocator: *mut RequestIdAllocator,
) -> u64 {
    if allocator.is_null() {
        return 0;
    }
    unsafe { &mut *allocator }.allocate()
}

/// # Safety
/// State is live and exclusive.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_lifecycle_begin(
    state: *mut RequestLifecycle,
    id: u64,
) -> bool {
    unsafe { &mut *state }.begin(id)
}

/// # Safety
/// State is live and exclusive.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_lifecycle_queue(
    state: *mut RequestLifecycle,
    id: u64,
) -> bool {
    unsafe { &mut *state }.queue(id)
}

/// # Safety
/// State is live and exclusive.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_lifecycle_take_queued(
    state: *mut RequestLifecycle,
) -> u64 {
    unsafe { &mut *state }.take_queued().unwrap_or(0)
}

/// # Safety
/// State is live and exclusive.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_lifecycle_terminal(
    state: *mut RequestLifecycle,
    id: u64,
    cause: TerminalCause,
) -> TerminalDecision {
    unsafe { &mut *state }.terminal(id, cause)
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_backend_terminal_error(
    cause: TerminalCause,
    persistent: bool,
) -> TerminalErrorView {
    terminal_error(cause, persistent)
}

/// # Safety
/// State is live and shared.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_lifecycle_is_cancelling(
    state: *const RequestLifecycle,
    id: u64,
) -> bool {
    unsafe { &*state }.is_cancelling(id)
}

/// # Safety
/// State is live and exclusive.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_lifecycle_finish(
    state: *mut RequestLifecycle,
    id: u64,
) -> bool {
    unsafe { &mut *state }.finish(id)
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_backend_process_outcome(
    normal_exit: bool,
    exit_code: i32,
) -> ProcessOutcome {
    if !normal_exit {
        ProcessOutcome::Crashed
    } else if exit_code != 0 {
        ProcessOutcome::NonZeroExit
    } else {
        ProcessOutcome::Success
    }
}

struct Pending {
    last_only: bool,
    streamed: String,
}

#[derive(Default)]
pub struct Frame {
    kind: u8,
    id: u64,
    payload: String,
    code: String,
    error: String,
}

pub(crate) fn strip_bom(bytes: &[u8]) -> &[u8] {
    bytes.strip_prefix(&[0xef, 0xbb, 0xbf]).unwrap_or(bytes)
}

impl Worker {
    fn track(&mut self, id: u64, last_only: bool) {
        self.pending.insert(
            id,
            Pending {
                last_only,
                streamed: String::new(),
            },
        );
    }

    fn push(&mut self, bytes: &[u8]) {
        if self.start != 0 {
            self.buffer.drain(..self.start);
            self.scanned -= self.start;
            self.start = 0;
        }
        self.buffer.extend_from_slice(bytes);
    }

    fn fatal(&mut self, kind: u8) -> Option<Frame> {
        self.buffer.clear();
        self.start = 0;
        self.scanned = 0;
        Some(Frame {
            kind,
            ..Frame::default()
        })
    }

    fn next(&mut self, limit: usize) -> Option<Frame> {
        loop {
            let newline = self.buffer[self.scanned..]
                .iter()
                .position(|byte| *byte == b'\n')
                .map(|offset| self.scanned + offset);
            let end = newline.unwrap_or(self.buffer.len());
            if limit != 0 && end - self.start > limit {
                return self.fatal(LIMIT);
            }
            if newline.is_none() {
                self.scanned = end;
                return None;
            }
            let raw = &self.buffer[self.start..end];
            self.start = end + 1;
            self.scanned = self.start;
            let trimmed = raw.trim_ascii();
            if trimmed.is_empty() {
                continue;
            }
            let Ok(Value::Object(mut object)) = serde_json::from_slice(strip_bom(trimmed)) else {
                return self.fatal(PROTOCOL_ERROR);
            };
            let id = object
                .get("id")
                .and_then(Value::as_str)
                .and_then(|id| id.trim().parse().ok());
            let Some(id) = id else { continue };
            let Some(pending) = self.pending.get_mut(&id) else {
                continue;
            };
            let payload = take_string(&mut object, "payload", "");
            if object.get("stream").and_then(Value::as_bool) == Some(true) {
                if pending.last_only {
                    pending.streamed.clone_from(&payload);
                } else {
                    pending.streamed.push_str(&payload);
                }
                return Some(Frame {
                    kind: STREAM,
                    id,
                    payload,
                    ..Frame::default()
                });
            }
            let pending = self.pending.remove(&id)?;
            let ok = object.get("ok").and_then(Value::as_bool) == Some(true);
            let payload = if ok && pending.last_only {
                payload
            } else {
                let mut all = pending.streamed;
                all.push_str(&payload);
                all
            };
            let mut frame = Frame {
                kind: if ok { COMPLETED } else { FAILED },
                id,
                payload,
                ..Frame::default()
            };
            if !ok {
                frame.code = take_string(&mut object, "errorCode", "worker_error");
                frame.error = take_string(&mut object, "error", "backend worker request failed");
            }
            return Some(frame);
        }
    }
}

fn take_string(object: &mut serde_json::Map<String, Value>, key: &str, fallback: &str) -> String {
    match object.remove(key) {
        Some(Value::String(value)) => value,
        _ => fallback.to_owned(),
    }
}

fn command(kind: u8, fields: &[&str], items: &[&str], flags: u8) -> Option<Vec<String>> {
    let bit = |mask| if flags & mask == 0 { "0" } else { "1" };
    let result = match (kind, fields) {
        (1, [path, sort]) => vec![
            "list",
            path,
            bit(1),
            sort,
            bit(2),
            bit(4),
            "--preview-mode",
            if flags & 8 != 0 { "direct" } else { "none" },
        ],
        (2, [root, query, sort]) => vec![
            "search",
            root,
            query,
            bit(1),
            sort,
            bit(2),
            bit(4),
            "--preview-mode",
            if flags & 8 != 0 { "direct" } else { "none" },
        ],
        (3, []) => vec!["devices"],
        (4..=6, [path]) => vec![
            match kind {
                4 => "mount",
                5 => "unmount",
                _ => "remount",
            },
            path,
        ],
        (7, [kind, archive, destination, mode, format, profile, policy]) => {
            return Some(vec!["archive-operation".into(), "--json".into(), json!({
                "kind":kind, "sources":items, "archivePath":archive, "destination":destination,
                "destinationMode":mode, "format":format, "profile":profile, "conflictPolicy":policy
            }).to_string()]);
        }
        (8, []) => {
            return Some(vec![
                "directory-metrics".into(),
                "--json".into(),
                json!({"paths":items}).to_string(),
            ]);
        }
        (9, [operation]) => {
            let mut args = vec!["utility", operation];
            args.extend_from_slice(items);
            args
        }
        (10, [mode, destination, policy, rename, progress]) => {
            let mut args = vec!["file-op", "--json-events", mode, destination, policy];
            if !rename.is_empty() {
                args.extend_from_slice(&["--rename", rename]);
            }
            args.extend_from_slice(&["--progress", progress]);
            args.extend_from_slice(items);
            args
        }
        _ => return None,
    };
    Some(result.into_iter().map(str::to_owned).collect())
}

fn worker_request(id: u64, arguments: &[&str], payload: &[u8], cancel: bool) -> Vec<u8> {
    let object = if cancel {
        json!({"version":1,"id":format!("cancel-{id}"),"arguments":["cancel", &id.to_string()]})
    } else {
        let mut object = json!({"version":1,"id":id.to_string(),"arguments":arguments});
        if !payload.is_empty() {
            object["stdinPayload"] =
                Value::String(String::from_utf8_lossy(strip_bom(payload)).into_owned());
        }
        object
    };
    let mut bytes = object.to_string().into_bytes();
    bytes.push(b'\n');
    bytes
}

pub struct Buffer(pub(crate) Vec<u8>);
pub struct Arguments(pub(crate) Vec<String>);

#[repr(C)]
pub struct FrameView {
    id: u64,
    kind: u8,
    payload: ExplorerCoreString,
    code: ExplorerCoreString,
    error: ExplorerCoreString,
}

pub(crate) fn view(value: &[u8]) -> ExplorerCoreString {
    ExplorerCoreString {
        data: value.as_ptr(),
        len: value.len(),
    }
}

pub(crate) unsafe fn array<'a, T>(data: *const T, len: usize) -> Option<&'a [T]> {
    if len == 0 {
        Some(&[])
    } else if data.is_null() || len > isize::MAX as usize / size_of::<T>() {
        None
    } else {
        Some(unsafe { slice::from_raw_parts(data, len) })
    }
}

pub(crate) unsafe fn strings(input: &ExplorerCoreStringList) -> Option<Vec<&str>> {
    unsafe { array(input.items, input.len) }?
        .iter()
        .map(|item| str::from_utf8(unsafe { array(item.data, item.len) }?).ok())
        .collect()
}

pub(crate) fn owned<T>(value: Option<T>) -> *mut T {
    value.map_or(ptr::null_mut(), |value| Box::into_raw(Box::new(value)))
}

macro_rules! free {
    ($name:ident, $type:ty) => {
        /// # Safety
        /// Null or a live owned allocation, consumed once.
        #[unsafe(no_mangle)]
        pub unsafe extern "C" fn $name(value: *mut $type) {
            if !value.is_null() {
                drop(unsafe { Box::from_raw(value) });
            }
        }
    };
}

pub(crate) use free;

free!(explorer_backend_worker_free, Worker);
free!(explorer_backend_frame_free, Frame);
free!(explorer_backend_buffer_free, Buffer);
free!(explorer_backend_arguments_free, Arguments);
free!(explorer_backend_lifecycle_free, RequestLifecycle);
free!(
    explorer_backend_request_id_allocator_free,
    RequestIdAllocator
);

#[unsafe(no_mangle)]
pub extern "C" fn explorer_backend_worker_new() -> *mut Worker {
    Box::into_raw(Box::new(Worker::default()))
}

/// # Safety
/// State is live and exclusive; arguments are readable and separate from it.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_worker_track(
    state: *mut Worker,
    id: u64,
    operation: ExplorerCoreString,
) {
    if let Some(operation) = unsafe { array(operation.data, operation.len) } {
        unsafe { &mut *state }.track(id, operation == b"directory-metrics");
    }
}

/// # Safety
/// State is live and exclusive.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_worker_forget(state: *mut Worker, id: u64) {
    unsafe { &mut *state }.pending.remove(&id);
}

/// # Safety
/// State is live and exclusive.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_worker_reset(state: *mut Worker) {
    *unsafe { &mut *state } = Worker::default();
}

/// # Safety
/// State is live and exclusive, chunk is readable and separate from state.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_worker_push(
    state: *mut Worker,
    chunk: ExplorerCoreString,
) {
    if let Some(bytes) = unsafe { array(chunk.data, chunk.len) } {
        unsafe { &mut *state }.push(bytes);
    }
}

/// # Safety
/// State is live and exclusive.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_worker_next(
    state: *mut Worker,
    limit: usize,
) -> *mut Frame {
    owned(unsafe { &mut *state }.next(limit))
}

/// # Safety
/// Frame is live; views borrow until free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_frame_view(frame: *const Frame) -> FrameView {
    let frame = unsafe { &*frame };
    FrameView {
        id: frame.id,
        kind: frame.kind,
        payload: view(frame.payload.as_bytes()),
        code: view(frame.code.as_bytes()),
        error: view(frame.error.as_bytes()),
    }
}

/// # Safety
/// Argument and payload ranges are readable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_worker_request(
    id: u64,
    arguments: ExplorerCoreStringList,
    payload: ExplorerCoreString,
    cancel: bool,
) -> *mut Buffer {
    let (Some(args), Some(payload)) = (unsafe { strings(&arguments) }, unsafe {
        array(payload.data, payload.len)
    }) else {
        return ptr::null_mut();
    };
    owned(Some(Buffer(worker_request(id, &args, payload, cancel))))
}

/// # Safety
/// Buffer is live; view borrows until free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_buffer_view(buffer: *const Buffer) -> ExplorerCoreString {
    view(&unsafe { &*buffer }.0)
}

/// # Safety
/// Both argument lists are readable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_command(
    kind: u8,
    fields: ExplorerCoreStringList,
    items: ExplorerCoreStringList,
    flags: u8,
) -> *mut Arguments {
    let (Some(fields), Some(items)) = (unsafe { strings(&fields) }, unsafe { strings(&items) })
    else {
        return ptr::null_mut();
    };
    owned(command(kind, &fields, &items, flags).map(Arguments))
}

/// # Safety
/// Arguments are live and readable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_arguments_count(args: *const Arguments) -> usize {
    unsafe { &*args }.0.len()
}

/// # Safety
/// Arguments are live and view borrows until free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_argument(
    args: *const Arguments,
    index: usize,
) -> ExplorerCoreString {
    unsafe { &*args }
        .0
        .get(index)
        .map_or(view(&[]), |arg| view(arg.as_bytes()))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn program_resolution_preserves_override_and_transport_fallbacks() {
        let fixture = tempfile::tempdir().unwrap();
        let bin = fixture.path().join("bin");
        let libexec = fixture.path().join("libexec");
        std::fs::create_dir(&bin).unwrap();
        std::fs::create_dir(&libexec).unwrap();
        let first = libexec.join("explorer_backend");
        std::fs::create_dir(&first).unwrap();
        let worker_dir = libexec.join("astrea");
        std::fs::create_dir(&worker_dir).unwrap();
        let second = worker_dir.join("explorer_backend");
        std::fs::write(&second, b"worker").unwrap();
        let base: Vec<_> = bin.to_string_lossy().encode_utf16().collect();
        let units = |p: &std::path::Path| p.to_string_lossy().encode_utf16().collect::<Vec<_>>();
        assert_eq!(backend_program(&[0xd800], &base, false), [0xd800]);
        assert_eq!(backend_program(&[], &base, false), units(&first));
        assert_eq!(backend_program(&[], &base, true), units(&second));
        std::fs::remove_dir(&first).unwrap();
        std::fs::remove_file(&second).unwrap();
        assert_eq!(backend_program(&[], &base, false), units(&first));
        assert_eq!(
            backend_program(&[], &base, true),
            units(&bin.join("explorer_backend"))
        );
    }

    #[test]
    fn worker_retains_progress_by_command_and_ignores_unknown_ids() {
        let mut worker = Worker::default();
        worker.track(1, false);
        worker.track(2, true);
        worker.push(
            b"{\"id\":\"9\",\"ok\":true}\n{\"id\":\"1\",\"stream\":true,\"payload\":\"one\"}\n",
        );
        assert_eq!(worker.next(256).unwrap().payload, "one");
        worker.push(b"{\"id\":\"2\",\"stream\":true,\"payload\":\"progress\"}\n{\"id\":\"2\",\"ok\":true,\"payload\":\"result\"}\n{\"id\":\"1\",\"ok\":true,\"payload\":\"two\"}\n");
        assert_eq!(worker.next(256).unwrap().payload, "progress");
        assert_eq!(worker.next(256).unwrap().payload, "result");
        assert_eq!(worker.next(256).unwrap().payload, "onetwo");
        assert!(worker.next(256).is_none());
    }

    #[test]
    fn worker_handles_fragmented_lines_and_enforces_limit_before_parsing() {
        let mut worker = Worker::default();
        worker.track(1, false);
        worker.push(b" \r\n{\"id\":\"1\",");
        assert!(worker.next(64).is_none());
        worker.push(b"\"ok\":true,\"payload\":\"ready\"}\r\n");
        assert_eq!(worker.next(64).unwrap().payload, "ready");
        worker.push(b"012345");
        assert_eq!(worker.next(5).unwrap().kind, LIMIT);
        worker.push(b"null\n");
        assert_eq!(worker.next(64).unwrap().kind, PROTOCOL_ERROR);
    }

    #[test]
    fn archive_password_is_not_part_of_command_arguments() {
        let args = command(
            7,
            &["extract", "/archive", "/dest", "here", "", "", "skip"],
            &["/source"],
            0,
        )
        .unwrap();
        assert_eq!(&args[..2], ["archive-operation", "--json"]);
        let request: Value = serde_json::from_str(&args[2]).unwrap();
        assert_eq!(request["sources"][0], "/source");
        assert_eq!(request["conflictPolicy"], "skip");
        assert!(request.get("password").is_none());
    }

    #[test]
    fn lifecycle_owns_queue_and_allows_only_one_terminal_and_cancel_transition() {
        let mut lifecycle = RequestLifecycle::default();
        assert!(lifecycle.queue(10));
        assert!(lifecycle.queue(11));
        assert_eq!(lifecycle.take_queued(), Some(10));
        assert_eq!(
            lifecycle.terminal(10, TerminalCause::Completed),
            TerminalDecision::Publish
        );
        assert_eq!(
            lifecycle.terminal(10, TerminalCause::Completed),
            TerminalDecision::Ignore
        );
        assert!(!lifecycle.is_cancelling(10));
        assert!(lifecycle.finish(10));
        assert_eq!(lifecycle.take_queued(), Some(11));
        assert!(lifecycle.finish(11));
        assert_eq!(lifecycle.take_queued(), None);
    }

    #[test]
    fn lifecycle_classifies_cancellation_and_timeout_as_process_actions() {
        let mut lifecycle = RequestLifecycle::default();
        assert!(lifecycle.begin(21));
        assert_eq!(
            lifecycle.terminal(21, TerminalCause::TimedOut),
            TerminalDecision::PublishAndCancel
        );
        assert!(lifecycle.is_cancelling(21));
        assert_eq!(
            lifecycle.terminal(21, TerminalCause::Cancelled),
            TerminalDecision::Ignore
        );
    }

    #[test]
    fn process_exit_classification_is_stable() {
        assert!(matches!(
            explorer_backend_process_outcome(true, 0),
            ProcessOutcome::Success
        ));
        assert!(matches!(
            explorer_backend_process_outcome(true, 7),
            ProcessOutcome::NonZeroExit
        ));
        assert!(matches!(
            explorer_backend_process_outcome(false, 0),
            ProcessOutcome::Crashed
        ));
    }

    #[test]
    fn request_id_allocator_starts_at_one_and_wraps_without_zero() {
        let mut allocator = RequestIdAllocator::default();
        assert_eq!(allocator.allocate(), 1);
        assert_eq!(allocator.allocate(), 2);

        allocator.next = u64::MAX;
        assert_eq!(allocator.allocate(), u64::MAX);
        assert_eq!(allocator.allocate(), 1);
    }

    #[test]
    fn output_capture_decision_applies_limit_without_narrowing_sizes() {
        assert_eq!(
            explorer_backend_output_capture_decision(4, 3, 8),
            OutputCaptureDecision {
                retained_bytes: 3,
                exceeded_limit: false,
            }
        );
        assert_eq!(
            explorer_backend_output_capture_decision(7, 4, 8),
            OutputCaptureDecision {
                retained_bytes: 1,
                exceeded_limit: true,
            }
        );
        assert_eq!(
            explorer_backend_output_capture_decision(u64::MAX - 1, 5, 0),
            OutputCaptureDecision {
                retained_bytes: 5,
                exceeded_limit: false,
            }
        );
        assert_eq!(
            explorer_backend_output_capture_decision(u64::MAX, 5, 1),
            OutputCaptureDecision {
                retained_bytes: 0,
                exceeded_limit: true,
            }
        );
    }
}
