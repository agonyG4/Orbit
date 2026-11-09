//! Directory metrics event decoding, shared by streamed and terminal responses.
use crate::ExplorerCoreString;
use crate::backend_protocol::{array, free, owned, strip_bom, view};
use serde_json::Value;

const OPERATION: &str = "directory-metrics";
const MISSING_RESULT: &str = "directory metrics did not produce one terminal result";
const INVALID_PROGRESS: &str = "directory metrics progress fields have incompatible types";
const INVALID_RESULT: &str = "directory metrics result fields have incompatible types";

fn failure_is_cancellation(code: &[u8]) -> bool {
    code == b"cancelled"
}

/// # Safety
/// Code must reference readable bytes.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_metrics_failure_is_cancelled(
    code: ExplorerCoreString,
) -> bool {
    unsafe { array(code.data, code.len) }.is_some_and(failure_is_cancellation)
}

#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct MetricsCounts {
    bytes: i64,
    file_count: i64,
    directory_count: i64,
    unreadable_count: i64,
    scanned_entry_count: i64,
}

fn count(value: &Value) -> Option<i64> {
    if let Some(n) = value.as_i64() {
        return (n >= 0).then_some(n);
    }
    let n = value.as_f64()?;
    ((0.0..9_223_372_036_854_775_808.0).contains(&n) && n.fract() == 0.0).then_some(n as i64)
}

fn counts(value: &Value) -> Option<MetricsCounts> {
    Some(MetricsCounts {
        bytes: count(&value["bytes"])?,
        file_count: count(&value["fileCount"])?,
        directory_count: count(&value["directoryCount"])?,
        unreadable_count: count(&value["unreadableCount"])?,
        scanned_entry_count: count(&value["scannedEntryCount"])?,
    })
}

struct ResultRecord {
    counts: MetricsCounts,
    state: String,
    error_code: String,
    error_message: String,
}

#[derive(Default)]
pub struct MetricsDecoded {
    progress: Vec<MetricsCounts>,
    result: Option<ResultRecord>,
    error: String,
}

fn validate_progress(value: &Value) -> Result<MetricsCounts, &'static str> {
    if value["operation"].as_str() != Some(OPERATION) || value["state"].as_str() != Some("running")
    {
        return Err(INVALID_PROGRESS);
    }
    counts(value).ok_or(INVALID_PROGRESS)
}

fn validate_result(value: &Value) -> Result<ResultRecord, &'static str> {
    let state = value["state"].as_str().ok_or(INVALID_RESULT)?;
    let ok = match state {
        "success" | "partial" => true,
        "cancelled" | "failed" => false,
        _ => return Err(INVALID_RESULT),
    };
    if value["operation"].as_str() != Some(OPERATION) || value["ok"].as_bool() != Some(ok) {
        return Err(INVALID_RESULT);
    }
    Ok(ResultRecord {
        counts: counts(value).ok_or(INVALID_RESULT)?,
        state: state.to_owned(),
        error_code: value["errorCode"].as_str().unwrap_or_default().into(),
        error_message: value["errorMessage"].as_str().unwrap_or_default().into(),
    })
}

fn decode(bytes: &[u8], streaming: bool) -> Result<MetricsDecoded, String> {
    let mut decoded = MetricsDecoded::default();
    if streaming {
        if let Ok(value) = serde_json::from_slice::<Value>(strip_bom(bytes.trim_ascii()))
            && value["event"].as_str() == Some("progress")
        {
            decoded.progress.push(validate_progress(&value)?);
        }
        return Ok(decoded);
    }
    for line in bytes.split(|byte| *byte == b'\n') {
        let line = line.trim_ascii();
        if line.is_empty() {
            continue;
        }
        let value: Value = serde_json::from_slice(strip_bom(line))
            .map_err(|error| format!("JSON parse failed: {error}"))?;
        if !value.is_object() {
            return Err("directory metrics event must be a JSON object".into());
        }
        if decoded.result.is_some() {
            return Err("directory metrics emitted data after its terminal result".into());
        }
        match value["event"].as_str() {
            Some("progress") => decoded.progress.push(validate_progress(&value)?),
            Some("result") => decoded.result = Some(validate_result(&value)?),
            _ => return Err(MISSING_RESULT.into()),
        }
    }
    if decoded.result.is_none() {
        return Err(MISSING_RESULT.into());
    }
    Ok(decoded)
}

#[repr(C)]
pub struct BackendMetricsView {
    operation: ExplorerCoreString,
    state: ExplorerCoreString,
    counts: MetricsCounts,
    error_code: ExplorerCoreString,
    error_message: ExplorerCoreString,
    progress_count: usize,
    error: ExplorerCoreString,
}

free!(explorer_backend_metrics_free, MetricsDecoded);

/// # Safety
/// Payload range must be readable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_metrics_decode(
    payload: ExplorerCoreString,
    streaming: bool,
) -> *mut MetricsDecoded {
    let result = unsafe { array(payload.data, payload.len) }
        .ok_or_else(|| "invalid metrics payload".to_owned())
        .and_then(|bytes| decode(bytes, streaming))
        .unwrap_or_else(|error| MetricsDecoded {
            error,
            ..MetricsDecoded::default()
        });
    owned(Some(result))
}

/// # Safety
/// Result must be live; view strings borrow until free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_metrics_view(
    decoded: *const MetricsDecoded,
) -> BackendMetricsView {
    let decoded = unsafe { &*decoded };
    let result = decoded.result.as_ref();
    BackendMetricsView {
        operation: view(OPERATION.as_bytes()),
        state: view(result.map_or("running", |record| &record.state).as_bytes()),
        counts: result.map_or(MetricsCounts::default(), |record| record.counts),
        error_code: view(result.map_or("", |record| &record.error_code).as_bytes()),
        error_message: view(result.map_or("", |record| &record.error_message).as_bytes()),
        progress_count: decoded.progress.len(),
        error: view(decoded.error.as_bytes()),
    }
}

/// # Safety
/// Result must be live.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_metrics_progress(
    decoded: *const MetricsDecoded,
    index: usize,
) -> MetricsCounts {
    unsafe { &*decoded }
        .progress
        .get(index)
        .copied()
        .unwrap_or_default()
}

#[cfg(test)]
mod tests {
    use super::*;

    fn result(bytes: &str) -> String {
        format!(
            r#"{{"event":"result","operation":"directory-metrics","ok":true,"state":"success","bytes":{bytes},"fileCount":1,"directoryCount":0,"unreadableCount":0,"scannedEntryCount":1}}"#
        )
    }

    #[test]
    fn metrics_preserves_full_i64_precision_and_rejects_out_of_range_values() {
        let decoded = decode(result("9223372036854775807").as_bytes(), false)
            .ok()
            .unwrap();
        assert_eq!(decoded.result.unwrap().counts.bytes, i64::MAX);
        assert!(decode(result("9223372036854775808").as_bytes(), false).is_err());
        assert!(decode(result("1.5").as_bytes(), false).is_err());
    }

    #[test]
    fn metrics_requires_one_terminal_record_and_ignores_live_terminal_records() {
        let terminal = result("42");
        assert!(
            decode(terminal.as_bytes(), true)
                .ok()
                .unwrap()
                .result
                .is_none()
        );
        assert!(decode(format!("{terminal}\n{terminal}").as_bytes(), false).is_err());
        assert!(decode(b"", false).is_err());
    }

    #[test]
    fn metrics_classifies_only_the_cancelled_failure_code_as_cancellation() {
        assert!(failure_is_cancellation(b"cancelled"));
        assert!(!failure_is_cancellation(b"protocol_error"));
        assert!(!failure_is_cancellation(b"Cancelled"));
    }
}
