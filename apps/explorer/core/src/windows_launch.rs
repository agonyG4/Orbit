//! Windows launcher process state and bounded LaunchRecord decoding.
use crate::{ExplorerCoreString, directory_index_ffi::ExplorerDirectoryKey};
use serde_json::Value;
use std::slice;

const MAX_OUTPUT: usize = 64 * 1024;

#[derive(Default)]
pub struct WindowsLaunch {
    requested_path: Vec<u16>,
    stdout: Vec<u8>,
    stderr: Vec<u8>,
    stdout_truncated: bool,
    running: bool,
    status: String,
    error: String,
    runner: String,
    machine: String,
    warnings: Vec<String>,
}

impl WindowsLaunch {
    fn begin(
        &mut self,
        process_busy: bool,
        has_program: bool,
        missing_program: bool,
        argument_count: usize,
        mode: &[u16],
        target: &[u16],
    ) -> bool {
        if self.running || process_busy {
            self.error = "windows_launch_already_running".into();
            return false;
        }
        let error = if !has_program {
            Some("invalid_launch_spec")
        } else if argument_count != 2
            || !mode.iter().copied().eq("--windows".encode_utf16())
            || target.is_empty()
        {
            Some("invalid_windows_launch_spec")
        } else if missing_program {
            Some("launcher_missing")
        } else {
            None
        };
        if let Some(error) = error {
            self.fail(error.into());
            return false;
        }
        self.stdout.clear();
        self.stderr.clear();
        self.stdout_truncated = false;
        self.requested_path.clear();
        self.requested_path.extend_from_slice(target);
        self.status = "Planning Windows launch...".into();
        self.error.clear();
        self.runner.clear();
        self.machine.clear();
        self.warnings.clear();
        self.running = true;
        true
    }

    fn append(&mut self, stderr: bool, bytes: &[u8]) {
        if !self.running {
            return;
        }
        let output = if stderr {
            &mut self.stderr
        } else {
            &mut self.stdout
        };
        let retained = bytes.len().min(MAX_OUTPUT - output.len());
        output.extend_from_slice(&bytes[..retained]);
        if !stderr && retained < bytes.len() {
            self.stdout_truncated = true;
        }
    }

    fn fail(&mut self, error: String) {
        self.running = false;
        self.status = "Windows launch failed".into();
        self.error = error;
        self.runner.clear();
        self.machine.clear();
        self.warnings.clear();
    }

    fn finish(&mut self, normal_exit: bool, exit_code: i32) -> bool {
        if !self.running {
            return false;
        }
        if !normal_exit || exit_code != 0 {
            let diagnostic = String::from_utf8_lossy(without_bom(&self.stderr));
            let diagnostic = diagnostic.trim();
            let error = if diagnostic.is_empty() {
                format!("astrea-launch exited with code {exit_code}")
            } else {
                diagnostic.to_owned()
            };
            self.fail(error);
        } else if self.stdout_truncated {
            self.fail("windows launcher protocol failure: output exceeds limit".into());
        } else {
            match parse_record(&self.stdout, &self.requested_path) {
                Ok(record) => {
                    self.running = false;
                    self.error.clear();
                    self.runner = record.runner;
                    self.machine = record.machine;
                    self.warnings = record.warnings;
                    let label = match self.runner.as_str() {
                        "umu-proton" => "UMU",
                        "wine" => "Wine",
                        runner => runner,
                    };
                    self.status = format!("Opening Windows application via {label}");
                }
                Err(error) => self.fail(error.into()),
            }
        }
        true
    }
}

struct Record {
    runner: String,
    machine: String,
    warnings: Vec<String>,
}

fn without_bom(bytes: &[u8]) -> &[u8] {
    bytes.strip_prefix(&[0xef, 0xbb, 0xbf]).unwrap_or(bytes)
}

fn parse_record(bytes: &[u8], requested_path: &[u16]) -> Result<Record, &'static str> {
    const MALFORMED: &str = "windows launcher protocol failure: malformed JSON";
    const UNEXPECTED: &str = "windows launcher protocol failure: unexpected LaunchRecord";
    const INVALID_WARNINGS: &str = "windows launcher protocol failure: invalid warnings";
    let record: Value = serde_json::from_slice(without_bom(bytes)).map_err(|_| MALFORMED)?;
    if !record.is_object() {
        return Err(MALFORMED);
    }
    let windows = &record["windows"];
    let runner = windows["runner"]
        .as_str()
        .filter(|value| !value.is_empty())
        .ok_or(UNEXPECTED)?;
    let machine = windows["machine"]
        .as_str()
        .filter(|value| !value.is_empty())
        .ok_or(UNEXPECTED)?;
    let warnings = windows["warnings"].as_array().ok_or(UNEXPECTED)?;
    if record["kind"].as_str() != Some("windows")
        || record["status"].as_str() != Some("ok")
        || !record["target"]
            .as_str()
            .is_some_and(|target| target.encode_utf16().eq(requested_path.iter().copied()))
    {
        return Err(UNEXPECTED);
    }
    let warnings = warnings
        .iter()
        .map(|warning| warning.as_str().map(str::to_owned).ok_or(INVALID_WARNINGS))
        .collect::<Result<Vec<_>, _>>()?;
    Ok(Record {
        runner: runner.into(),
        machine: machine.into(),
        warnings,
    })
}

#[repr(C)]
pub struct WindowsLaunchView {
    running: bool,
    status: ExplorerCoreString,
    error: ExplorerCoreString,
    runner: ExplorerCoreString,
    machine: ExplorerCoreString,
    warning_count: usize,
}

fn view(value: &str) -> ExplorerCoreString {
    ExplorerCoreString {
        data: value.as_ptr(),
        len: value.len(),
    }
}

unsafe fn bytes(value: &ExplorerCoreString) -> Option<&[u8]> {
    if value.len == 0 {
        Some(&[])
    } else if value.data.is_null() || value.len > isize::MAX as usize {
        None
    } else {
        Some(unsafe { slice::from_raw_parts(value.data, value.len) })
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_windows_launch_new() -> *mut WindowsLaunch {
    Box::into_raw(Box::new(WindowsLaunch::default()))
}

/// # Safety
/// A live owned allocation, consumed once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_windows_launch_free(state: *mut WindowsLaunch) {
    drop(unsafe { Box::from_raw(state) });
}

/// # Safety
/// Live readable state. Returned strings borrow until the next mutation.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_windows_launch_view(
    state: *const WindowsLaunch,
) -> WindowsLaunchView {
    let state = unsafe { &*state };
    WindowsLaunchView {
        running: state.running,
        status: view(&state.status),
        error: view(&state.error),
        runner: view(&state.runner),
        machine: view(&state.machine),
        warning_count: state.warnings.len(),
    }
}

/// # Safety
/// Live readable state. Returned string borrows until the next mutation.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_windows_launch_warning(
    state: *const WindowsLaunch,
    index: usize,
) -> ExplorerCoreString {
    unsafe { &*state }
        .warnings
        .get(index)
        .map_or(view(""), |item| view(item))
}

/// # Safety
/// Live exclusive state. Argument ranges are readable and separate from state.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_windows_launch_begin(
    state: *mut WindowsLaunch,
    process_busy: bool,
    has_program: bool,
    missing_program: bool,
    argument_count: usize,
    mode: ExplorerDirectoryKey,
    target: ExplorerDirectoryKey,
) -> bool {
    let (Ok(mode), Ok(target)) = (unsafe { mode.units() }, unsafe { target.units() }) else {
        return false;
    };
    unsafe { &mut *state }.begin(
        process_busy,
        has_program,
        missing_program,
        argument_count,
        mode,
        target,
    )
}

/// # Safety
/// Live exclusive state. Chunk is readable and separate from state.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_windows_launch_append(
    state: *mut WindowsLaunch,
    stderr: bool,
    chunk: ExplorerCoreString,
) {
    if let Some(bytes) = unsafe { bytes(&chunk) } {
        unsafe { &mut *state }.append(stderr, bytes);
    }
}

/// # Safety
/// Live exclusive state.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_windows_launch_finish(
    state: *mut WindowsLaunch,
    normal_exit: bool,
    exit_code: i32,
) -> bool {
    unsafe { &mut *state }.finish(normal_exit, exit_code)
}

/// # Safety
/// Live exclusive state. Message is readable and separate from state.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_windows_launch_failed_to_start(
    state: *mut WindowsLaunch,
    message: ExplorerCoreString,
) -> bool {
    let state = unsafe { &mut *state };
    if !state.running {
        return false;
    }
    let message = unsafe { bytes(&message) }.unwrap_or_default();
    let message = if message.is_empty() {
        "launcher_start_failed".into()
    } else {
        String::from_utf8_lossy(&message[..message.len().min(MAX_OUTPUT)]).into_owned()
    };
    state.fail(message);
    true
}

#[cfg(test)]
mod tests {
    use super::*;

    fn state() -> WindowsLaunch {
        let mut state = WindowsLaunch::default();
        assert!(state.begin(
            false,
            true,
            false,
            2,
            &"--windows".encode_utf16().collect::<Vec<_>>(),
            &"/tmp/game.exe".encode_utf16().collect::<Vec<_>>()
        ));
        state
    }

    fn record(target: &str, warnings: Value) -> Vec<u8> {
        serde_json::json!({"kind": "windows", "status": "ok", "target": target,
                           "windows": {"runner": "wine", "machine": "x86_64", "warnings": warnings}})
            .to_string().into_bytes()
    }

    #[test]
    fn rejects_another_target_and_non_string_warnings() {
        let mut first = state();
        first.append(false, &record("/tmp/other.exe", serde_json::json!([])));
        first.finish(true, 0);
        assert!(first.error.ends_with("unexpected LaunchRecord"));
        let mut second = state();
        second.append(false, &record("/tmp/game.exe", serde_json::json!([4])));
        second.finish(true, 0);
        assert!(second.error.ends_with("invalid warnings"));
    }

    #[test]
    fn truncated_success_stream_is_not_accepted_as_a_complete_record() {
        let mut state = state();
        let bytes = record("/tmp/game.exe", serde_json::json!([]));
        state.append(false, &bytes);
        state.append(false, &vec![b' '; MAX_OUTPUT]);
        assert_eq!(state.stdout.len(), MAX_OUTPUT);
        assert!(state.finish(true, 0));
        assert!(state.error.ends_with("output exceeds limit"));
    }

    #[test]
    fn accepts_chunked_bom_prefixed_record_and_preserves_warning_text() {
        let mut state = state();
        state.append(false, &[0xef, 0xbb, 0xbf]);
        let bytes = record("/tmp/game.exe", serde_json::json!(["⚠ GameMode"]));
        for part in bytes.chunks(7) {
            state.append(false, part);
        }
        assert!(state.finish(true, 0));
        assert_eq!(state.status, "Opening Windows application via Wine");
        assert_eq!(state.warnings, ["⚠ GameMode"]);
        assert!(!state.finish(true, 0));
    }
}
