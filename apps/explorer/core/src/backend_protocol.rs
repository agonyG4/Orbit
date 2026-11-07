//! Backend command and persistent worker wire protocol.
use crate::{ExplorerCoreString, ExplorerCoreStringList};
use serde_json::{Value, json};
use std::{collections::HashMap, ptr, slice, str};

const STREAM: u8 = 1;
const COMPLETED: u8 = 2;
const FAILED: u8 = 3;
const LIMIT: u8 = 4;
const PROTOCOL_ERROR: u8 = 5;

#[derive(Default)]
pub struct Worker {
    buffer: Vec<u8>,
    start: usize,
    scanned: usize,
    pending: HashMap<u64, Pending>,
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
}
