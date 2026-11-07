//! File and archive operation event streams.
use crate::ExplorerCoreString;
use crate::backend_protocol::{array, free, owned, strip_bom, view};
use crate::backend_rows::integer;
use serde_json::{Map, Value};

#[derive(Default)]
pub struct BackendEvents {
    progress: Vec<Value>,
    items: Vec<Value>,
    result: Value,
    error: String,
}

fn text(row: &Value, key: &str) -> ExplorerCoreString {
    view(row[key].as_str().unwrap_or_default().as_bytes())
}

fn validate_progress(row: &Value, archive: bool) -> Result<(), String> {
    let (numbers, strings, message): (&[&str], &[&str], &str) = if archive {
        (
            &["doneCount", "totalCount", "progress", "percent"],
            &["operation", "phase"],
            "archive operation progress fields have incompatible types",
        )
    } else {
        (
            &["done", "total", "percent"],
            &["path", "name"],
            "file operation progress fields have incompatible types",
        )
    };
    if numbers.iter().all(|key| row[*key].is_number())
        && strings.iter().all(|key| row[*key].is_string())
    {
        Ok(())
    } else {
        Err(message.into())
    }
}

fn decode(bytes: &[u8], archive: bool, streaming: bool) -> Result<BackendEvents, String> {
    let mut events = BackendEvents::default();
    if streaming {
        if let Ok(row) = serde_json::from_slice::<Value>(strip_bom(bytes.trim_ascii()))
            && row["event"].as_str() == Some("progress")
        {
            validate_progress(&row, archive)?;
            events.progress.push(row);
        }
        return Ok(events);
    }

    let operation = if archive {
        "archive operation"
    } else {
        "file operation"
    };
    let mut result = Map::new();
    for line in bytes.split(|byte| *byte == b'\n') {
        let line = line.trim_ascii();
        if line.is_empty() {
            continue;
        }
        let row: Value = serde_json::from_slice(strip_bom(line))
            .map_err(|error| format!("JSON parse failed: {error}"))?;
        if !row.is_object() {
            return Err(format!("{operation} event must be a JSON object"));
        }
        match row["event"].as_str().unwrap_or_default() {
            "start" => (),
            "progress" => {
                validate_progress(&row, archive)?;
                events.progress.push(row);
            }
            "item" if !archive => {
                if ["source", "target", "status"]
                    .iter()
                    .any(|key| row[*key].as_str().unwrap_or_default().is_empty())
                {
                    return Err("file operation item fields are incomplete".into());
                }
                events.items.push(row);
            }
            "done" if !archive => {
                result.insert("ok".into(), Value::Bool(true));
                for key in ["mode", "destination", "done", "total", "percent", "state"] {
                    result.insert(key.into(), row[key].clone());
                }
            }
            "error" if !archive => {
                result.insert("ok".into(), Value::Bool(false));
                for (key, wire) in [
                    ("mode", "mode"),
                    ("errorCode", "code"),
                    ("errorMessage", "message"),
                ] {
                    result.insert(key.into(), row[wire].clone());
                }
            }
            "result" if archive => events.result = row,
            event => return Err(format!("unknown {operation} event '{event}'")),
        }
    }
    if !archive && !result.is_empty() {
        events.result = Value::Object(result);
    }
    if events.result.is_null() {
        return Err(format!("{operation} did not produce a terminal event"));
    }
    Ok(events)
}

fn list<'a>(row: &'a Value, key: &str) -> &'a [Value] {
    row[key].as_array().map_or(&[], Vec::as_slice)
}

free!(explorer_backend_events_free, BackendEvents);

/// # Safety
/// Input must be readable during the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_events_decode(
    input: ExplorerCoreString,
    archive: bool,
    streaming: bool,
) -> *mut BackendEvents {
    let result = unsafe { array(input.data, input.len) }
        .ok_or_else(|| "invalid input".to_owned())
        .and_then(|input| decode(input, archive, streaming));
    owned(Some(result.unwrap_or_else(|error| BackendEvents {
        error,
        ..BackendEvents::default()
    })))
}

#[repr(C)]
pub struct EventsView {
    progress_count: usize,
    item_count: usize,
    capability_count: usize,
    error: ExplorerCoreString,
}

/// # Safety
/// Events must be live; views borrow until free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_events_view(events: *const BackendEvents) -> EventsView {
    let events = unsafe { &*events };
    EventsView {
        progress_count: events.progress.len(),
        item_count: events.items.len(),
        capability_count: list(&events.result, "capabilities").len(),
        error: view(events.error.as_bytes()),
    }
}

/// # Safety
/// Events must be live; views borrow until free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_events_profile(
    events: *const BackendEvents,
    index: usize,
    item: usize,
) -> ExplorerCoreString {
    let events = unsafe { &*events };
    let row = list(&events.result, "capabilities")
        .get(index)
        .unwrap_or(&Value::Null);
    view(
        list(row, "profiles")
            .iter()
            .filter_map(Value::as_str)
            .nth(item)
            .unwrap_or_default()
            .as_bytes(),
    )
}

#[repr(C)]
pub struct EventFileProgress {
    mode: ExplorerCoreString,
    done_count: i32,
    total_count: i32,
    percent: i32,
    path: ExplorerCoreString,
    file_name: ExplorerCoreString,
    done_bytes: i64,
    total_bytes: i64,
}

/// # Safety
/// Events must be live; views borrow until free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_events__file_progress(
    events: *const BackendEvents,
    index: usize,
) -> EventFileProgress {
    let events = unsafe { &*events };
    let row = events.progress.get(index).unwrap_or(&Value::Null);
    EventFileProgress {
        mode: text(row, "mode"),
        done_count: i32::try_from(integer(&row["done"])).unwrap_or_default(),
        total_count: i32::try_from(integer(&row["total"])).unwrap_or_default(),
        percent: i32::try_from(integer(&row["percent"])).unwrap_or_default(),
        path: text(row, "path"),
        file_name: text(row, "name"),
        done_bytes: integer(&row["bytesDone"]),
        total_bytes: integer(&row["bytesTotal"]),
    }
}

#[repr(C)]
pub struct EventArchiveProgress {
    operation: ExplorerCoreString,
    phase: ExplorerCoreString,
    done_count: i32,
    total_count: i32,
    bytes_done: i64,
    bytes_total: i64,
    progress: f64,
    percent: i32,
    current_path: ExplorerCoreString,
    current_name: ExplorerCoreString,
    status_text: ExplorerCoreString,
}

/// # Safety
/// Events must be live; views borrow until free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_events__archive_progress(
    events: *const BackendEvents,
    index: usize,
) -> EventArchiveProgress {
    let events = unsafe { &*events };
    let row = events.progress.get(index).unwrap_or(&Value::Null);
    EventArchiveProgress {
        operation: text(row, "operation"),
        phase: text(row, "phase"),
        done_count: i32::try_from(integer(&row["doneCount"])).unwrap_or_default(),
        total_count: i32::try_from(integer(&row["totalCount"])).unwrap_or_default(),
        bytes_done: if row["bytesDone"].is_number() {
            integer(&row["bytesDone"])
        } else {
            -1
        },
        bytes_total: if row["bytesTotal"].is_number() {
            integer(&row["bytesTotal"])
        } else {
            -1
        },
        progress: row["progress"].as_f64().unwrap_or_default(),
        percent: i32::try_from(integer(&row["percent"])).unwrap_or_default(),
        current_path: text(row, "currentPath"),
        current_name: text(row, "currentName"),
        status_text: text(row, "statusText"),
    }
}

#[repr(C)]
pub struct EventFileResult {
    ok: bool,
    mode: ExplorerCoreString,
    destination: ExplorerCoreString,
    done_count: i32,
    total_count: i32,
    percent: i32,
    state: ExplorerCoreString,
    error_code: ExplorerCoreString,
    error_message: ExplorerCoreString,
}

/// # Safety
/// Events must be live; views borrow until free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_events__file_result(
    events: *const BackendEvents,
) -> EventFileResult {
    let events = unsafe { &*events };
    let row = &events.result;
    EventFileResult {
        ok: row["ok"].as_bool().unwrap_or_default(),
        mode: text(row, "mode"),
        destination: text(row, "destination"),
        done_count: i32::try_from(integer(&row["done"])).unwrap_or_default(),
        total_count: i32::try_from(integer(&row["total"])).unwrap_or_default(),
        percent: i32::try_from(integer(&row["percent"])).unwrap_or_default(),
        state: text(row, "state"),
        error_code: text(row, "errorCode"),
        error_message: text(row, "errorMessage"),
    }
}

#[repr(C)]
pub struct EventArchiveResult {
    operation: ExplorerCoreString,
    state: ExplorerCoreString,
    error_code: ExplorerCoreString,
    error_message: ExplorerCoreString,
    destination: ExplorerCoreString,
    phase: ExplorerCoreString,
    done_count: i32,
    total_count: i32,
    bytes_done: i64,
    bytes_total: i64,
    progress: f64,
    percent: i32,
}

/// # Safety
/// Events must be live; views borrow until free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_events__archive_result(
    events: *const BackendEvents,
) -> EventArchiveResult {
    let events = unsafe { &*events };
    let row = &events.result;
    EventArchiveResult {
        operation: text(row, "operation"),
        state: text(row, "state"),
        error_code: text(row, "errorCode"),
        error_message: text(row, "errorMessage"),
        destination: text(row, "destination"),
        phase: text(row, "phase"),
        done_count: i32::try_from(integer(&row["doneCount"])).unwrap_or_default(),
        total_count: i32::try_from(integer(&row["totalCount"])).unwrap_or_default(),
        bytes_done: if row["bytesDone"].is_number() {
            integer(&row["bytesDone"])
        } else {
            -1
        },
        bytes_total: if row["bytesTotal"].is_number() {
            integer(&row["bytesTotal"])
        } else {
            -1
        },
        progress: row["progress"].as_f64().unwrap_or_default(),
        percent: i32::try_from(integer(&row["percent"])).unwrap_or_default(),
    }
}

#[repr(C)]
pub struct EventFileItem {
    source: ExplorerCoreString,
    target: ExplorerCoreString,
    status: ExplorerCoreString,
    error_code: ExplorerCoreString,
    error_message: ExplorerCoreString,
}

/// # Safety
/// Events must be live; views borrow until free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_events__file_item(
    events: *const BackendEvents,
    index: usize,
) -> EventFileItem {
    let events = unsafe { &*events };
    let row = events.items.get(index).unwrap_or(&Value::Null);
    EventFileItem {
        source: text(row, "source"),
        target: text(row, "target"),
        status: text(row, "status"),
        error_code: text(row, "errorCode"),
        error_message: text(row, "message"),
    }
}

#[repr(C)]
pub struct EventCapability {
    id: ExplorerCoreString,
    label: ExplorerCoreString,
    extension: ExplorerCoreString,
    create_supported: bool,
    extract_supported: bool,
    create_provider: ExplorerCoreString,
    extract_provider: ExplorerCoreString,
    create_password_supported: bool,
    extract_password_supported: bool,
    profiles: usize,
}

/// # Safety
/// Events must be live; views borrow until free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_events__capability(
    events: *const BackendEvents,
    index: usize,
) -> EventCapability {
    let events = unsafe { &*events };
    let row = list(&events.result, "capabilities")
        .get(index)
        .unwrap_or(&Value::Null);
    EventCapability {
        id: text(row, "id"),
        label: text(row, "label"),
        extension: text(row, "extension"),
        create_supported: row["createSupported"].as_bool().unwrap_or_default(),
        extract_supported: row["extractSupported"].as_bool().unwrap_or_default(),
        create_provider: text(row, "createProvider"),
        extract_provider: text(row, "extractProvider"),
        create_password_supported: row["createPasswordSupported"].as_bool().unwrap_or_default(),
        extract_password_supported: row["extractPasswordSupported"]
            .as_bool()
            .unwrap_or_default(),
        profiles: list(row, "profiles")
            .iter()
            .filter(|value| value.is_string())
            .count(),
    }
}
