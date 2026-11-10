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
