//! Startup trace timing and process-wide suppression of repeated milestones.
use crate::ExplorerCoreString;
use crate::backend_protocol::{array, view};
use std::fmt::Write;
use std::{collections::HashSet, sync::Mutex, time::Instant};

#[derive(Default)]
struct StartupTrace {
    start: Option<Instant>,
    seen: HashSet<Vec<u8>>,
}

impl StartupTrace {
    fn elapsed_ms(&mut self, first_only: Option<&[u8]>) -> Option<f64> {
        if let Some(mark) = first_only {
            if self.seen.contains(mark) {
                return None;
            }
            self.seen.insert(mark.to_vec());
        }
        Some(
            self.start
                .map_or(0.0, |start| start.elapsed().as_secs_f64() * 1000.0),
        )
    }
}

static TRACE: std::sync::LazyLock<Mutex<StartupTrace>> =
    std::sync::LazyLock::new(|| Mutex::new(StartupTrace::default()));

fn trace_line(elapsed_ms: f64, milestone: &[u8], detail: &[u8]) -> Vec<u8> {
    let milestone = milestone
        .split(|byte| *byte == 0)
        .next()
        .unwrap_or_default();
    let detail = detail.split(|byte| *byte == 0).next().unwrap_or_default();
    let mut line = format!("[startup-trace] {elapsed_ms:10.2} ms  ").into_bytes();
    line.extend_from_slice(milestone);
    line.resize(line.len() + 36usize.saturating_sub(milestone.len()), b' ');
    line.push(b' ');
    line.extend_from_slice(detail);
    line.push(b'\n');
    line
}

static ENABLED: std::sync::LazyLock<bool> = std::sync::LazyLock::new(|| {
    std::env::var_os("ASTREA_EXPLORER_STARTUP_TRACE").is_some_and(|value| value == "1")
});

#[unsafe(no_mangle)]
pub extern "C" fn explorer_startup_trace_enabled() -> bool {
    *ENABLED
}

/// # Safety
/// Milestone and detail are readable byte ranges during this call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_startup_trace_emit(
    milestone: ExplorerCoreString,
    detail: ExplorerCoreString,
    first_only: bool,
) {
    if !*ENABLED {
        return;
    }
    let _ = std::panic::catch_unwind(|| {
        let Some(mark) = (unsafe { array(milestone.data, milestone.len) }) else {
            return;
        };
        let Some(detail) = (unsafe { array(detail.data, detail.len) }) else {
            return;
        };
        let elapsed = TRACE
            .lock()
            .ok()
            .and_then(|mut state| state.elapsed_ms(first_only.then_some(mark)));
        if let Some(elapsed) = elapsed {
            use std::io::Write as _;
            let mut output = std::io::stderr().lock();
            let _ = output.write_all(&trace_line(elapsed, mark, detail));
            let _ = output.flush();
        }
    });
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_startup_trace_start() {
    if let Ok(mut state) = TRACE.lock() {
        state.start = Some(Instant::now());
    }
}

/// # Safety
/// The milestone byte range is readable during the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_startup_trace_elapsed_ms(
    milestone: ExplorerCoreString,
    first_only: bool,
) -> f64 {
    let Some(mark) = (unsafe { array(milestone.data, milestone.len) }) else {
        return -1.0;
    };
    TRACE
        .lock()
        .ok()
        .and_then(|mut state| state.elapsed_ms(first_only.then_some(mark)))
        .unwrap_or(-1.0)
}

#[derive(Default)]
pub struct FrameTrace {
    last: Option<FrameObservation>,
    detail: String,
}

struct FrameObservation {
    path: Vec<u8>,
    rows: i32,
    named: i32,
    refined: i32,
    loading: bool,
}

impl FrameTrace {
    fn observe(
        &mut self,
        path: &[u8],
        rows: i32,
        named: i32,
        refined: i32,
        loading: bool,
    ) -> &[u8] {
        if self.last.as_ref().is_some_and(|last| {
            last.path == path
                && last.rows == rows
                && last.named == named
                && last.refined == refined
                && last.loading == loading
        }) {
            return &[];
        }
        let last = self.last.get_or_insert_with(|| FrameObservation {
            path: Vec::new(),
            rows: 0,
            named: 0,
            refined: 0,
            loading: false,
        });
        last.path.clear();
        last.path.extend_from_slice(path);
        last.rows = rows;
        last.named = named;
        last.refined = refined;
        last.loading = loading;

        self.detail.clear();
        let path = String::from_utf8_lossy(path);
        let _ = write!(
            self.detail,
            "path={path} rows={rows} iconsNamed={named} metadataRefined={refined} loading={}",
            u8::from(loading)
        );
        self.detail.as_bytes()
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_frame_trace_new() -> *mut FrameTrace {
    Box::into_raw(Box::new(FrameTrace::default()))
}

/// # Safety
/// Consume a live trace once, or pass null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_frame_trace_free(trace: *mut FrameTrace) {
    if !trace.is_null() {
        drop(unsafe { Box::from_raw(trace) });
    }
}

/// # Safety
/// The trace is live and exclusive. The path must be readable and separate
/// from the trace. The returned bytes borrow the trace until its next mutation.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_frame_trace_observe(
    trace: &mut FrameTrace,
    path: ExplorerCoreString,
    rows: i32,
    named: i32,
    refined: i32,
    loading: bool,
) -> ExplorerCoreString {
    let Some(path) = (unsafe { array(path.data, path.len) }) else {
        return view(&[]);
    };
    view(trace.observe(path, rows, named, refined, loading))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn trace_output_uses_c_string_byte_width_and_terminates_with_newline() {
        assert_eq!(
            trace_line(12.5, "á".as_bytes(), b"data\0ignored"),
            format!("[startup-trace]      12.50 ms  á{} data\n", " ".repeat(34)).as_bytes()
        );
        let milestone = b"a\0ignored";
        assert_eq!(
            trace_line(0.0, milestone, b""),
            format!("[startup-trace]       0.00 ms  a{} \n", " ".repeat(35)).as_bytes()
        );
    }

    #[test]
    fn a_loading_change_is_logged_even_when_the_folder_and_counts_match() {
        let mut trace = FrameTrace::default();
        assert_eq!(
            trace.observe(b"/tmp", 1, 1, 0, true),
            b"path=/tmp rows=1 iconsNamed=1 metadataRefined=0 loading=1"
        );
        assert!(trace.observe(b"/tmp", 1, 1, 0, true).is_empty());
        assert_eq!(
            trace.observe(b"/tmp", 1, 1, 0, false),
            b"path=/tmp rows=1 iconsNamed=1 metadataRefined=0 loading=0"
        );
    }

    #[test]
    fn ordinary_marks_do_not_suppress_later_first_marks() {
        let mut trace = StartupTrace::default();
        assert_eq!(trace.elapsed_ms(None), Some(0.0));
        assert_eq!(trace.elapsed_ms(Some(b"window")), Some(0.0));
        assert_eq!(trace.elapsed_ms(Some(b"window")), None);
        assert_eq!(trace.elapsed_ms(Some(b"worker")), Some(0.0));
    }
}
