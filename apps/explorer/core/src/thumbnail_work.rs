//! Background scan and decoded thumbnail decisions shared by Qt adapters.
use crate::backend_protocol::array;
use crate::{
    ExplorerCoreString, ExplorerCoreStringList, directory_index_ffi::ExplorerDirectoryKey,
};
use std::collections::{HashMap, HashSet, VecDeque};
use std::ffi::c_void;

pub struct ThumbnailScan {
    pending: VecDeque<(Vec<u16>, i32)>,
    active: (Vec<u16>, i32),
    visited: i32,
    cache: Vec<u16>,
    prepared: Vec<Vec<u16>>,
}

#[derive(Default)]
struct ThumbnailDecodedCacheEntry {
    key: String,
    cost: i64,
    previous: Option<usize>,
    next: Option<usize>,
}

#[derive(Default)]
pub struct ThumbnailDecodedCache {
    budget: i64,
    cost: i64,
    // Index-linked LRU keeps both lookup and recency updates O(1) on hits.
    entries: HashMap<String, usize>,
    nodes: Vec<Option<ThumbnailDecodedCacheEntry>>,
    free_nodes: Vec<usize>,
    oldest: Option<usize>,
    newest: Option<usize>,
}

impl ThumbnailDecodedCache {
    fn set_budget(&mut self, budget: i64) -> Vec<String> {
        self.budget = budget.max(0);
        self.evict_to_budget()
    }

    fn touch(&mut self, key: &str) -> bool {
        let Some(&index) = self.entries.get(key) else {
            return false;
        };
        if self.newest != Some(index) {
            self.unlink(index);
            self.push_newest(index);
        }
        true
    }

    fn insert(&mut self, key: String, cost: i64) -> Vec<String> {
        let cost = cost.max(1);
        if cost > self.budget {
            return Vec::new();
        }
        if let Some(index) = self.entries.get(&key).copied() {
            self.remove(index);
        }
        let index = self.free_nodes.pop().unwrap_or_else(|| {
            self.nodes.push(None);
            self.nodes.len() - 1
        });
        self.entries.insert(key.clone(), index);
        self.nodes[index] = Some(ThumbnailDecodedCacheEntry {
            key,
            cost,
            previous: None,
            next: None,
        });
        self.push_newest(index);
        self.cost = self.cost.saturating_add(cost);
        self.evict_to_budget()
    }

    fn unlink(&mut self, index: usize) {
        let Some(entry) = self.nodes[index].as_ref() else {
            return;
        };
        let (previous, next) = (entry.previous, entry.next);
        if let Some(previous) = previous {
            self.nodes[previous].as_mut().unwrap().next = next;
        } else {
            self.oldest = next;
        }
        if let Some(next) = next {
            self.nodes[next].as_mut().unwrap().previous = previous;
        } else {
            self.newest = previous;
        }
        if let Some(entry) = self.nodes[index].as_mut() {
            entry.previous = None;
            entry.next = None;
        }
    }

    fn push_newest(&mut self, index: usize) {
        if let Some(previous) = self.newest {
            self.nodes[previous].as_mut().unwrap().next = Some(index);
            self.nodes[index].as_mut().unwrap().previous = Some(previous);
        } else {
            self.oldest = Some(index);
        }
        self.newest = Some(index);
    }

    fn remove(&mut self, index: usize) -> String {
        self.unlink(index);
        let entry = self.nodes[index].take().unwrap();
        self.cost = self.cost.saturating_sub(entry.cost);
        self.entries.remove(&entry.key);
        self.free_nodes.push(index);
        entry.key
    }

    fn evict_to_budget(&mut self) -> Vec<String> {
        let mut evicted = Vec::new();
        while self.cost > self.budget {
            let Some(index) = self.oldest else { break };
            evicted.push(self.remove(index));
        }
        evicted
    }
}

fn under(path: &[u16], root: &[u16]) -> bool {
    !root.is_empty()
        && path
            .strip_prefix(root)
            .is_some_and(|rest| rest.is_empty() || rest.first() == Some(&u16::from(b'/')))
}

impl ThumbnailScan {
    fn new(root: &[u16], cache: Vec<u16>, prepared: Vec<Vec<u16>>) -> Option<Self> {
        if root.is_empty() || under(root, &cache) {
            return None;
        }
        Some(Self {
            pending: VecDeque::from([(root.to_vec(), 0)]),
            active: (Vec::new(), 0),
            visited: 0,
            cache,
            prepared,
        })
    }

    fn next(&mut self) -> &[u16] {
        self.active = if self.visited < explorer_thumbnail_limits().visited {
            self.pending.pop_front().unwrap_or_default()
        } else {
            (Vec::new(), 0)
        };
        &self.active.0
    }

    fn visit(&mut self) -> bool {
        if self.visited >= explorer_thumbnail_limits().visited {
            return false;
        }
        self.visited += 1;
        true
    }

    fn push(&mut self, child: &[u16]) {
        let limits = explorer_thumbnail_limits();
        if self.active.1 < limits.depth
            && self.pending.len() < limits.pending
            && !child.is_empty()
            && !under(child, &self.cache)
        {
            self.pending.push_back((child.to_vec(), self.active.1 + 1));
        }
    }

    fn prepared(&self, path: &[u16], mode: u8) -> bool {
        !under(path, &self.cache)
            && match mode {
                0 => self.prepared.iter().any(|root| under(path, root)),
                1 => true,
                _ => false,
            }
    }
}

#[derive(Default)]
pub struct ScannedFiles {
    files: Vec<(String, i64)>,
    next: usize,
}

fn scan_files(
    root: &str,
    cache: &str,
    prepared: &[String],
    offset: usize,
    mut local: impl FnMut(&str) -> bool,
    mut mode: impl FnMut(&str) -> u8,
    mut readable: impl FnMut(&str) -> bool,
    mut cancelled: impl FnMut() -> bool,
) -> ScannedFiles {
    let mut result = ScannedFiles::default();
    let Ok(root_metadata) = std::fs::symlink_metadata(root) else {
        return result;
    };
    if cancelled()
        || root_metadata.file_type().is_symlink()
        || !root_metadata.is_dir()
        || !local(root)
    {
        return result;
    }
    let units = |s: &str| s.encode_utf16().collect::<Vec<_>>();
    let Some(mut scan) = ThumbnailScan::new(
        &units(root),
        units(cache),
        prepared.iter().map(|p| units(p)).collect(),
    ) else {
        return result;
    };
    let mut files = Vec::new();
    while !cancelled() {
        let directory = String::from_utf16_lossy(scan.next());
        if directory.is_empty() {
            break;
        }
        if (directory != root && !scan.prepared(&units(&directory), mode(&directory)))
            || !local(&directory)
        {
            continue;
        }
        let Ok(entries) = std::fs::read_dir(&directory) else {
            continue;
        };
        for entry in entries.flatten() {
            if cancelled() {
                break;
            }
            let name = entry.file_name().to_string_lossy().into_owned();
            if name.starts_with('.') {
                continue;
            }
            let Ok(kind) = entry.file_type() else {
                continue;
            };
            if kind.is_symlink() || (!kind.is_dir() && !kind.is_file()) {
                continue;
            }
            if !scan.visit() {
                break;
            }
            let path = entry.path().to_string_lossy().into_owned();
            if kind.is_dir() {
                scan.push(&units(&path));
                continue;
            }
            let suffix = name
                .rsplit_once('.')
                .map_or("", |(_, suffix)| suffix)
                .to_lowercase();
            let supported = unsafe {
                explorer_thumbnail_supported(
                    ExplorerCoreString {
                        data: suffix.as_ptr(),
                        len: suffix.len(),
                    },
                    false,
                )
            };
            if !readable(&path) || !supported || !scan.prepared(&units(&path), mode(&path)) {
                continue;
            }
            let modified = entry
                .metadata()
                .ok()
                .and_then(|m| m.modified().ok())
                .map_or(0, |time| match time.duration_since(std::time::UNIX_EPOCH) {
                    Ok(d) => i64::try_from(d.as_millis()).unwrap_or(i64::MAX),
                    Err(e) => {
                        let nanos = e.duration().as_nanos();
                        -i64::try_from(nanos.saturating_add(999_999) / 1_000_000)
                            .unwrap_or(i64::MAX)
                    }
                });
            files.push((path, modified));
        }
    }
    files.sort_unstable_by(|a, b| {
        b.1.cmp(&a.1)
            .then_with(|| a.0.encode_utf16().cmp(b.0.encode_utf16()))
    });
    let count = files.len();
    if count == 0 {
        return result;
    }
    let start = if count > 512 {
        offset.min(count - 1)
    } else {
        0
    };
    result.next = if count > 512 {
        (start + 512) % count
    } else {
        0
    };
    result.files = (0..count.min(512))
        .map(|i| files[(start + i) % count].clone())
        .collect();
    result
}

type ScanPredicate = unsafe extern "C" fn(*mut c_void, ExplorerCoreString) -> bool;
type ScanMode = unsafe extern "C" fn(*mut c_void, ExplorerCoreString) -> u8;
type ScanCancelled = unsafe extern "C" fn(*mut c_void) -> bool;

fn scan_string(value: &str) -> ExplorerCoreString {
    ExplorerCoreString {
        data: value.as_ptr(),
        len: value.len(),
    }
}

/// # Safety
/// All inputs and callback context remain live for this synchronous call. Callbacks
/// must not unwind or retain string views. The returned snapshot is freed once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_scan_files(
    root: ExplorerCoreString,
    cache: ExplorerCoreString,
    prepared: ExplorerCoreStringList,
    offset: usize,
    context: *mut c_void,
    local: ScanPredicate,
    mode: ScanMode,
    cancelled: ScanCancelled,
) -> *mut ScannedFiles {
    let run = || -> Option<ScannedFiles> {
        // SAFETY: input ranges and descriptors remain readable for the call.
        let root = std::str::from_utf8(unsafe { array(root.data, root.len) }?).ok()?;
        let cache = std::str::from_utf8(unsafe { array(cache.data, cache.len) }?).ok()?;
        let prepared = unsafe { array(prepared.items, prepared.len) }?
            .iter()
            .map(|item| {
                std::str::from_utf8(unsafe { array(item.data, item.len) }?)
                    .ok()
                    .map(str::to_owned)
            })
            .collect::<Option<Vec<_>>>()?;
        Some(scan_files(
            root,
            cache,
            &prepared,
            offset,
            |path| unsafe { local(context, scan_string(path)) },
            |path| unsafe { mode(context, scan_string(path)) },
            |path| crate::runtime_paths::access_path(path, libc::R_OK),
            || unsafe { cancelled(context) },
        ))
    };
    std::panic::catch_unwind(std::panic::AssertUnwindSafe(run))
        .ok()
        .flatten()
        .map_or(std::ptr::null_mut(), |result| {
            Box::into_raw(Box::new(result))
        })
}

/// # Safety
/// `result` is null or an owned scan snapshot, consumed exactly once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_scan_files_free(result: *mut ScannedFiles) {
    if !result.is_null() {
        drop(unsafe { Box::from_raw(result) });
    }
}

/// # Safety
/// `result` is a live snapshot. The returned string borrows it.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_scan_files_item(
    result: &ScannedFiles,
    index: usize,
    modified: *mut i64,
) -> ExplorerCoreString {
    let Some((path, time)) = result.files.get(index) else {
        return scan_string("");
    };
    if !modified.is_null() {
        unsafe { *modified = *time };
    }
    scan_string(path)
}

/// # Safety
/// `result` is a live snapshot, and `next` is a writable output.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_scan_files_count(
    result: &ScannedFiles,
    next: *mut usize,
) -> usize {
    if !next.is_null() {
        unsafe { *next = result.next };
    }
    result.files.len()
}

/// # Safety
/// All descriptors and their UTF-16 ranges must be readable for the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_scan_new(
    root: ExplorerDirectoryKey,
    cache: ExplorerDirectoryKey,
    prepared: *const ExplorerDirectoryKey,
    count: usize,
) -> *mut ThumbnailScan {
    let result = || {
        let root = unsafe { root.units() }.ok()?;
        let cache = unsafe { cache.units() }.ok()?.to_vec();
        let prepared = unsafe { array(prepared, count) }?
            .iter()
            .map(|root| unsafe { root.units() }.ok().map(<[u16]>::to_vec))
            .collect::<Option<Vec<_>>>()?;
        ThumbnailScan::new(root, cache, prepared)
    };
    crate::backend_protocol::owned(result())
}

/// # Safety
/// Consume a live scan exactly once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_scan_free(scan: *mut ThumbnailScan) {
    if !scan.is_null() {
        drop(unsafe { Box::from_raw(scan) });
    }
}

/// # Safety
/// Scan must be live and exclusively owned. The result borrows the scan.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_scan_next(
    scan: *mut ThumbnailScan,
) -> ExplorerDirectoryKey {
    let path = unsafe { &mut *scan }.next();
    ExplorerDirectoryKey {
        data: path.as_ptr(),
        len: path.len(),
    }
}

/// # Safety
/// Scan must be live and exclusively owned.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_scan_visit(scan: *mut ThumbnailScan) -> bool {
    unsafe { &mut *scan }.visit()
}

/// # Safety
/// Scan must be live and exclusive; child must be readable and separate from scan.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_scan_push(
    scan: *mut ThumbnailScan,
    child: ExplorerDirectoryKey,
) {
    if let Ok(child) = unsafe { child.units() } {
        unsafe { &mut *scan }.push(child);
    }
}

/// # Safety
/// Scan must be live and the path must be readable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_scan_prepared(
    scan: *const ThumbnailScan,
    path: ExplorerDirectoryKey,
    mode: u8,
) -> bool {
    unsafe { path.units() }.is_ok_and(|path| unsafe { &*scan }.prepared(path, mode))
}

#[repr(C)]
pub struct ThumbnailLimits {
    pub visited: i32,
    pub depth: i32,
    pub pending: usize,
    pub batch: usize,
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_thumbnail_limits() -> ThumbnailLimits {
    ThumbnailLimits {
        visited: 4096,
        depth: 4,
        pending: 256,
        batch: 4,
    }
}

/// # Safety
/// The descriptor must reference readable bytes.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_supported(
    value: ExplorerCoreString,
    filesystem: bool,
) -> bool {
    let Some(value) = (unsafe { array(value.data, value.len) }) else {
        return false;
    };
    let allowed = if filesystem {
        "ext4 ext3 ext2 btrfs xfs zfs f2fs bcachefs tmpfs overlay ntfs ntfs3 vfat exfat"
    } else {
        "jpg jpeg png gif bmp webp svg avif heic heif tiff tif tga ico psd jxl exr dds ppm pbm pgm pdf mp4 mkv avi mov webm flv wmv m4v ts 3gp ogv rm rmvb vob divx f4v m2ts mts mpg mpeg asf m2v h264 h265 hevc exe appimage"
    };
    allowed
        .split_ascii_whitespace()
        .any(|entry| entry.as_bytes() == value)
}

#[repr(C)]
pub struct ThumbnailCandidate {
    path: ExplorerDirectoryKey,
    modified: i64,
}

#[repr(C)]
pub struct ThumbnailWindow {
    count: usize,
    next: usize,
}

/// # Safety
/// Candidates and their paths must be readable; output must contain at least
/// min(count, 512) writable indices and must not alias the inputs.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_window(
    candidates: *const ThumbnailCandidate,
    count: usize,
    offset: usize,
    output: *mut usize,
) -> ThumbnailWindow {
    let Some(input) = (unsafe { array(candidates, count) }) else {
        return ThumbnailWindow { count: 0, next: 0 };
    };
    let mut indices: Vec<_> = input
        .iter()
        .enumerate()
        .map(|(i, candidate)| {
            (
                i,
                candidate.modified,
                unsafe { candidate.path.units() }.unwrap_or_default(),
            )
        })
        .collect();
    indices.sort_unstable_by(|left, right| {
        right
            .1
            .cmp(&left.1)
            .then(left.2.cmp(right.2))
            .then(left.0.cmp(&right.0))
    });
    let start = if count > 512 {
        offset.min(count - 1)
    } else {
        0
    };
    let size = count.min(512);
    for i in 0..size {
        unsafe { output.add(i).write(indices[(start + i) % count].0) };
    }
    ThumbnailWindow {
        count: size,
        next: if count > 512 {
            (start + size) % count
        } else {
            0
        },
    }
}

#[repr(C)]
pub struct ThumbnailSchedule {
    index: usize,
    delay: i32,
}

/// Runtime state for folder visits and background scan progress.
#[derive(Default)]
pub struct ThumbnailFolders {
    observed: Vec<u16>,
    confirmed: Vec<u16>,
    scans: HashMap<Vec<u16>, (i64, i32)>,
}

/// Background preparation lifecycle decisions shared with the Qt adapter.
#[derive(Default)]
pub struct ThumbnailPreparationWork {
    enabled: bool,
    foreground_busy: bool,
    scan_running: bool,
    request: u64,
    request_pending: bool,
    candidates: Vec<Vec<u16>>,
    candidates_revision: u64,
    batch_revision: Option<u64>,
    batch_consumed: usize,
    batch_used: usize,
    batch_indices: Vec<usize>,
}

impl ThumbnailPreparationWork {
    fn clear_candidates(&mut self) {
        self.batch_revision = None;
        self.batch_consumed = 0;
        self.batch_used = 0;
        self.batch_indices.clear();
        if !self.candidates.is_empty() {
            self.candidates.clear();
            self.candidates_revision = self.candidates_revision.wrapping_add(1);
        }
    }

    fn push_candidate(&mut self, path: &[u16]) {
        self.candidates.push(path.to_vec());
        self.candidates_revision = self.candidates_revision.wrapping_add(1);
    }

    fn begin_batch(&mut self, revision: u64) -> bool {
        if revision != self.candidates_revision {
            return false;
        }
        self.batch_revision = Some(revision);
        self.batch_consumed = 0;
        self.batch_used = 0;
        self.batch_indices.clear();
        true
    }

    fn batch_step(&mut self, revision: u64, bytes: usize) -> bool {
        if self.batch_revision != Some(revision)
            || revision != self.candidates_revision
            || self.batch_consumed >= self.candidates.len()
        {
            return false;
        }
        let index = self.batch_consumed;
        self.batch_consumed += 1;
        let cost = self.batch_used.saturating_add(bytes.saturating_add(8));
        if bytes != 0 && cost <= 262_144 {
            self.batch_indices.push(index);
            self.batch_used = cost;
        }
        self.batch_consumed < self.candidates.len()
            && self.batch_indices.len() < explorer_thumbnail_limits().batch
    }

    fn batch_selected(&self, revision: u64, index: usize) -> Option<usize> {
        (self.batch_revision == Some(revision))
            .then(|| self.batch_indices.get(index).copied())
            .flatten()
    }

    fn finish_batch(&mut self, revision: u64) -> Option<ThumbnailBatch> {
        if self.batch_revision != Some(revision) || revision != self.candidates_revision {
            return None;
        }
        let plan = ThumbnailBatch {
            count: self.batch_indices.len(),
            consumed: self.batch_consumed,
        };
        self.candidates.drain(..plan.consumed);
        if plan.consumed > 0 {
            self.candidates_revision = self.candidates_revision.wrapping_add(1);
        }
        self.batch_revision = None;
        self.batch_consumed = 0;
        self.batch_used = 0;
        self.batch_indices.clear();
        Some(plan)
    }

    fn set_enabled(&mut self, enabled: bool) -> bool {
        if self.enabled == enabled {
            return false;
        }
        self.enabled = enabled;
        if !enabled {
            self.clear_candidates();
        }
        true
    }

    fn set_foreground_busy(&mut self, busy: bool) -> bool {
        if self.foreground_busy == busy {
            return false;
        }
        self.foreground_busy = busy;
        true
    }

    fn begin_scan(&mut self) -> bool {
        if self.scan_running {
            return false;
        }
        self.scan_running = true;
        true
    }

    fn finish_scan(&mut self) -> bool {
        std::mem::replace(&mut self.scan_running, false)
    }

    fn delay(&self, requested_ms: i32) -> i32 {
        if self.enabled {
            requested_ms.max(10)
        } else {
            0
        }
    }

    fn ready(&self, foreground_pending: bool, idle_elapsed_ms: i64, idle_required_ms: i64) -> bool {
        self.enabled
            && !self.foreground_busy
            && !foreground_pending
            && idle_elapsed_ms >= idle_required_ms
            && !self.request_pending
            && !self.scan_running
    }

    fn finish_request(&mut self, request: u64) -> bool {
        if request == 0 || !self.request_pending || self.request != request {
            return false;
        }
        self.request = 0;
        self.request_pending = false;
        true
    }

    fn begin_request(&mut self) -> bool {
        if self.request_pending {
            return false;
        }
        self.request_pending = true;
        self.request = 0;
        true
    }

    fn bind_request(&mut self, request: u64) {
        if !self.request_pending {
            return;
        }
        if request == 0 {
            self.request_pending = false;
        } else {
            self.request = request;
        }
    }
}

/// # Safety
/// State must be exclusive and path readable/separate from state.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_work_clear_candidates(
    state: &mut ThumbnailPreparationWork,
) {
    state.clear_candidates();
}

/// # Safety
/// State must be exclusive and path readable/separate from state.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_work_push_candidate(
    state: &mut ThumbnailPreparationWork,
    path: ExplorerDirectoryKey,
) -> bool {
    let Ok(path) = (unsafe { path.units() }) else {
        return false;
    };
    state.push_candidate(path);
    true
}

/// # Safety
/// State must be live.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_work_candidate_count(
    state: *const ThumbnailPreparationWork,
) -> usize {
    unsafe { &*state }.candidates.len()
}

/// # Safety
/// State must be live; returned path borrows it until its next mutation.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_work_candidate_revision(
    state: *const ThumbnailPreparationWork,
) -> u64 {
    unsafe { &*state }.candidates_revision
}

/// # Safety
/// State must be live; returned path borrows it until its next mutation.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_work_candidate_at(
    state: *const ThumbnailPreparationWork,
    index: usize,
) -> ExplorerDirectoryKey {
    unsafe { &*state }.candidates.get(index).map_or(
        ExplorerDirectoryKey {
            data: std::ptr::null(),
            len: 0,
        },
        |path| ExplorerDirectoryKey {
            data: path.as_ptr(),
            len: path.len(),
        },
    )
}

/// # Safety
/// State must be exclusive.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_work_begin_batch(
    state: &mut ThumbnailPreparationWork,
    revision: u64,
) -> bool {
    state.begin_batch(revision)
}

/// # Safety
/// State must be exclusive.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_work_batch_step(
    state: &mut ThumbnailPreparationWork,
    revision: u64,
    bytes: usize,
) -> bool {
    state.batch_step(revision, bytes)
}

/// # Safety
/// State must be live.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_work_batch_selected(
    state: *const ThumbnailPreparationWork,
    revision: u64,
    index: usize,
) -> usize {
    unsafe { &*state }
        .batch_selected(revision, index)
        .unwrap_or(usize::MAX)
}

/// # Safety
/// State must be exclusive; output must be writable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_work_finish_batch(
    state: &mut ThumbnailPreparationWork,
    revision: u64,
    output: *mut ThumbnailBatch,
) -> bool {
    if output.is_null() {
        return false;
    }
    let Some(plan) = state.finish_batch(revision) else {
        return false;
    };
    unsafe {
        output.write(plan);
    }
    true
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_thumbnail_work_new() -> *mut ThumbnailPreparationWork {
    Box::into_raw(Box::default())
}

/// # Safety
/// Consume a live handle exactly once, or pass null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_work_free(state: *mut ThumbnailPreparationWork) {
    if !state.is_null() {
        drop(unsafe { Box::from_raw(state) });
    }
}

/// # Safety
/// State must be exclusive.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_work_set_enabled(
    state: &mut ThumbnailPreparationWork,
    enabled: bool,
) -> bool {
    state.set_enabled(enabled)
}

/// # Safety
/// State must be exclusive.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_work_set_foreground_busy(
    state: &mut ThumbnailPreparationWork,
    busy: bool,
) -> bool {
    state.set_foreground_busy(busy)
}

/// # Safety
/// State must be live.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_work_delay(
    state: *const ThumbnailPreparationWork,
    requested_ms: i32,
) -> i32 {
    unsafe { &*state }.delay(requested_ms)
}

/// # Safety
/// State must be exclusive.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_work_ready(
    state: *const ThumbnailPreparationWork,
    foreground_pending: bool,
    idle_elapsed_ms: i64,
    idle_required_ms: i64,
) -> bool {
    unsafe { &*state }.ready(foreground_pending, idle_elapsed_ms, idle_required_ms)
}

/// # Safety
/// State must be exclusive.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_work_begin_scan(
    state: &mut ThumbnailPreparationWork,
) -> bool {
    state.begin_scan()
}

/// # Safety
/// State must be exclusive.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_work_finish_scan(
    state: &mut ThumbnailPreparationWork,
) -> bool {
    state.finish_scan()
}

/// # Safety
/// State must be exclusive.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_work_start_request(
    state: &mut ThumbnailPreparationWork,
) -> bool {
    state.begin_request()
}

/// # Safety
/// State must be exclusive.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_work_bind_request(
    state: &mut ThumbnailPreparationWork,
    request: u64,
) {
    state.bind_request(request);
}

/// # Safety
/// State must be exclusive.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_work_finish_request(
    state: &mut ThumbnailPreparationWork,
    request: u64,
) -> bool {
    state.finish_request(request)
}

/// # Safety
/// State must be live.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_work_accept_scan(
    state: *const ThumbnailPreparationWork,
    cancelled: bool,
) -> bool {
    unsafe { &*state }.enabled && !cancelled
}

impl ThumbnailFolders {
    fn observe(&mut self, path: &[u16], dwell_ms: i32) -> i32 {
        if path.is_empty() {
            self.observed.clear();
            return 0;
        }
        if self.observed == path {
            return -1;
        }
        self.observed = path.to_vec();
        dwell_ms.max(1)
    }

    fn confirm(&mut self) -> &[u16] {
        if self.observed.is_empty() || self.confirmed == self.observed {
            return &[];
        }
        self.confirmed.clone_from(&self.observed);
        &self.confirmed
    }

    fn schedule(&mut self, roots: &[&[u16]], now: i64, rescan: i32) -> ThumbnailFolderSchedule {
        let active: HashSet<_> = roots.iter().copied().collect();
        self.scans
            .retain(|path, _| active.contains(path.as_slice()));
        let mut plan = ThumbnailSchedule {
            index: roots.len(),
            delay: rescan.clamp(100, 60_000),
        };
        let mut earliest = None;
        let mut offset = 0;
        for (index, &root) in roots.iter().enumerate() {
            let (deadline, next_offset) = self.scans.get(root).copied().unwrap_or_default();
            plan.delay = i64::from(plan.delay).min(deadline.saturating_sub(now).max(10)) as i32;
            if deadline <= now && earliest.is_none_or(|time| deadline < time) {
                plan.index = index;
                earliest = Some(deadline);
                offset = next_offset;
            }
        }
        ThumbnailFolderSchedule { plan, offset }
    }
}

#[repr(C)]
pub struct ThumbnailFolderSchedule {
    plan: ThumbnailSchedule,
    offset: i32,
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_thumbnail_folders_new() -> *mut ThumbnailFolders {
    Box::into_raw(Box::new(ThumbnailFolders::default()))
}

/// # Safety
/// Consume a live handle exactly once, or pass null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_folders_free(state: *mut ThumbnailFolders) {
    if !state.is_null() {
        drop(unsafe { Box::from_raw(state) });
    }
}

/// # Safety
/// State must be exclusive and path must be readable and separate from state.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_folders_observe(
    state: &mut ThumbnailFolders,
    path: ExplorerDirectoryKey,
    dwell_ms: i32,
) -> i32 {
    unsafe { path.units() }.map_or(-1, |path| state.observe(path, dwell_ms))
}

/// # Safety
/// State must be exclusive. The view borrows state until its next use.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_folders_confirm(
    state: &mut ThumbnailFolders,
) -> ExplorerDirectoryKey {
    let path = state.confirm();
    ExplorerDirectoryKey {
        data: path.as_ptr(),
        len: path.len(),
    }
}

/// # Safety
/// State must be exclusive; roots and their keys must be readable and separate from state.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_folders_schedule(
    state: &mut ThumbnailFolders,
    roots: *const ExplorerDirectoryKey,
    count: usize,
    now: i64,
    rescan: i32,
) -> ThumbnailFolderSchedule {
    let roots = unsafe { array(roots, count) }.and_then(|roots| {
        roots
            .iter()
            .map(|root| unsafe { root.units() }.ok())
            .collect::<Option<Vec<_>>>()
    });
    roots.map_or(
        ThumbnailFolderSchedule {
            plan: ThumbnailSchedule {
                index: count,
                delay: 100,
            },
            offset: 0,
        },
        |roots| state.schedule(&roots, now, rescan),
    )
}

/// # Safety
/// State must be exclusive; path must be readable and separate from state.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_folders_scanned(
    state: &mut ThumbnailFolders,
    path: ExplorerDirectoryKey,
    now: i64,
    rescan: i32,
    offset: i32,
) {
    if let Ok(path) = unsafe { path.units() } {
        state
            .scans
            .insert(path.to_vec(), (scan_rescan_deadline(now, rescan), offset));
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_thumbnail_folders_reset_scans(state: &mut ThumbnailFolders) {
    state.scans.clear();
}

#[repr(C)]
pub struct ThumbnailBatch {
    count: usize,
    consumed: usize,
}

type BatchCandidate = unsafe extern "C" fn(*mut std::ffi::c_void, usize) -> usize;

/// # Safety
/// Callback and context must be valid for the call. Output must hold four indices.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_batch(
    count: usize,
    candidate: Option<BatchCandidate>,
    context: *mut std::ffi::c_void,
    output: *mut usize,
) -> ThumbnailBatch {
    let mut plan = ThumbnailBatch {
        count: 0,
        consumed: 0,
    };
    let Some(candidate) = candidate.filter(|_| !output.is_null()) else {
        return plan;
    };
    let mut used = 0usize;
    while plan.consumed < count && plan.count < explorer_thumbnail_limits().batch {
        let index = plan.consumed;
        plan.consumed += 1;
        let bytes = unsafe { candidate(context, index) };
        let cost = used.saturating_add(bytes.saturating_add(8));
        if bytes == 0 || cost > 262_144 {
            continue;
        }
        unsafe { output.add(plan.count).write(index) };
        plan.count += 1;
        used = cost;
    }
    plan
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_thumbnail_fixed_device(major_number: u32, minor_number: u32) -> bool {
    let Ok(device) = std::fs::canonicalize(format!("/sys/dev/block/{major_number}:{minor_number}"))
    else {
        return true;
    };
    if device
        .as_os_str()
        .as_encoded_bytes()
        .windows(4)
        .any(|part| part == b"/usb")
    {
        return false;
    }
    !device
        .ancestors()
        .take(4)
        .take_while(|path| path.starts_with("/sys") && *path != std::path::Path::new("/sys"))
        .any(|path| {
            use std::io::Read;
            let mut flag = [0; 8];
            std::fs::File::open(path.join("removable"))
                .and_then(|mut file| file.read(&mut flag))
                .is_ok_and(|n| flag[..n].trim_ascii() == b"1")
        })
}

fn storage_eligible(valid: bool, ready: bool, filesystem: &[u8], path: &str) -> bool {
    if !valid
        || !ready
        || !unsafe {
            explorer_thumbnail_supported(
                ExplorerCoreString {
                    data: filesystem.as_ptr(),
                    len: filesystem.len(),
                },
                true,
            )
        }
    {
        return false;
    }
    #[cfg(target_os = "linux")]
    {
        use std::os::unix::fs::MetadataExt;
        let Ok(metadata) = std::fs::metadata(path) else {
            return false;
        };
        let device = metadata.dev();
        let major = (((device >> 8) & 0xfff) | ((device >> 32) & 0xfffff000)) as u32;
        let minor = ((device & 0xff) | ((device >> 12) & 0xffffff00)) as u32;
        explorer_thumbnail_fixed_device(major, minor)
    }
    #[cfg(not(target_os = "linux"))]
    {
        let _ = path;
        true
    }
}

#[cfg(target_os = "linux")]
fn mount_filesystem(mountinfo: &[u8], path: &std::path::Path) -> Option<Vec<u8>> {
    use std::os::unix::ffi::OsStringExt;

    let mut best: Option<(usize, Vec<u8>)> = None;
    for line in mountinfo.split(|byte| *byte == b'\n') {
        let Some(separator) = line.windows(3).position(|part| part == b" - ") else {
            continue;
        };
        let Some(mount) = line[..separator].split(|byte| *byte == b' ').nth(4) else {
            continue;
        };
        let Some(kind) = line[separator + 3..].split(|byte| *byte == b' ').next() else {
            continue;
        };
        let mut decoded = Vec::with_capacity(mount.len());
        let mut cursor = 0;
        while cursor < mount.len() {
            if mount[cursor] == b'\\'
                && cursor + 3 < mount.len()
                && mount[cursor + 1..cursor + 4]
                    .iter()
                    .all(|byte| (b'0'..=b'7').contains(byte))
            {
                let octal = &mount[cursor + 1..cursor + 4];
                let value = u16::from(octal[0] - b'0') * 64
                    + u16::from(octal[1] - b'0') * 8
                    + u16::from(octal[2] - b'0');
                if let Ok(byte) = u8::try_from(value) {
                    decoded.push(byte);
                    cursor += 4;
                    continue;
                }
            }
            decoded.push(mount[cursor]);
            cursor += 1;
        }
        let length = decoded.len();
        let mount = std::path::PathBuf::from(std::ffi::OsString::from_vec(decoded));
        if path.starts_with(mount)
            && best
                .as_ref()
                .is_none_or(|(previous, _)| length >= *previous)
        {
            best = Some((length, kind.to_vec()));
        }
    }
    best.map(|(_, kind)| kind)
}

fn local_storage_path(path: &str) -> Option<bool> {
    #[cfg(target_os = "linux")]
    {
        let canonical = match std::fs::canonicalize(path) {
            Ok(path) => path,
            Err(_) => return Some(false),
        };
        let mountinfo = std::fs::read("/proc/self/mountinfo").ok()?;
        let filesystem = mount_filesystem(&mountinfo, &canonical)?;
        let Ok(name) = std::ffi::CString::new(path.as_bytes()) else {
            return Some(false);
        };
        let mut stats = std::mem::MaybeUninit::<libc::statvfs>::uninit();
        // SAFETY: name is NUL-terminated and stats is writable for the syscall.
        let ready = unsafe { libc::statvfs(name.as_ptr(), stats.as_mut_ptr()) == 0 };
        Some(storage_eligible(true, ready, &filesystem, path))
    }
    #[cfg(not(target_os = "linux"))]
    {
        let _ = path;
        None
    }
}

/// # Safety
/// Path is a readable UTF-8 byte range.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_storage_probe(path: ExplorerCoreString) -> u8 {
    std::panic::catch_unwind(|| {
        let bytes = unsafe { array(path.data, path.len) }?;
        let path = std::str::from_utf8(bytes).ok()?;
        local_storage_path(path)
    })
    .ok()
    .flatten()
    .map_or(2, u8::from)
}

fn parse_folder_mode(mode: &[u8]) -> Option<u8> {
    match mode {
        b"automatic" => Some(0),
        b"always" => Some(1),
        b"on-open" => Some(2),
        _ => None,
    }
}

#[repr(i32)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum FolderFact {
    Absolute = 0,
    Directory = 1,
    Symlink = 2,
    Storage = 3,
}

fn folder_observation_eligible(fact: &mut impl FnMut(FolderFact) -> bool, eligible: bool) -> bool {
    eligible
        && fact(FolderFact::Absolute)
        && !fact(FolderFact::Symlink)
        && fact(FolderFact::Directory)
        && fact(FolderFact::Storage)
}

fn folder_mode_request(mode: &[u8], fact: &mut impl FnMut(FolderFact) -> bool) -> Option<u8> {
    let mode = parse_folder_mode(mode)?;
    (fact(FolderFact::Directory) && !fact(FolderFact::Symlink) && fact(FolderFact::Storage))
        .then_some(mode)
}

unsafe fn folder_fact_callback(
    path: &[u16],
    context: *mut std::ffi::c_void,
    callback: Option<unsafe extern "C" fn(*mut std::ffi::c_void, i32) -> bool>,
) -> impl FnMut(FolderFact) -> bool + '_ {
    let name = String::from_utf16_lossy(path);
    move |fact| {
        if fact == FolderFact::Absolute {
            return crate::runtime_paths::is_qt_absolute_path(path);
        }
        if fact == FolderFact::Storage || path.first() == Some(&u16::from(b':')) {
            return callback.is_some_and(|callback| unsafe { callback(context, fact as i32) });
        }
        match fact {
            FolderFact::Directory => std::fs::metadata(&name).is_ok_and(|info| info.is_dir()),
            FolderFact::Symlink => {
                std::fs::symlink_metadata(&name).is_ok_and(|info| info.file_type().is_symlink())
            }
            _ => false,
        }
    }
}

/// # Safety
/// The path and synchronous callback context must remain readable during the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_folder_observation_eligible(
    eligible: bool,
    path: ExplorerDirectoryKey,
    context: *mut std::ffi::c_void,
    callback: Option<unsafe extern "C" fn(*mut std::ffi::c_void, i32) -> bool>,
) -> bool {
    let Ok(path) = (unsafe { path.units() }) else {
        return false;
    };
    folder_observation_eligible(
        &mut unsafe { folder_fact_callback(path, context, callback) },
        eligible,
    )
}

/// # Safety
/// Mode and path must be readable, and the callback context must remain live.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_folder_mode_request(
    mode: ExplorerCoreString,
    path: ExplorerDirectoryKey,
    context: *mut std::ffi::c_void,
    callback: Option<unsafe extern "C" fn(*mut std::ffi::c_void, i32) -> bool>,
) -> i32 {
    let Ok(path) = (unsafe { path.units() }) else {
        return -1;
    };
    unsafe { array(mode.data, mode.len) }
        .and_then(|mode| {
            folder_mode_request(mode, &mut unsafe {
                folder_fact_callback(path, context, callback)
            })
        })
        .map_or(-1, i32::from)
}

/// # Safety
/// Path is a readable UTF-16 range; the returned buffer must be freed once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_folder_canonical(
    path: ExplorerDirectoryKey,
) -> *mut crate::backend_protocol::Buffer {
    std::panic::catch_unwind(|| {
        let path = unsafe { path.units() }.ok()?;
        let path = String::from_utf16_lossy(path);
        let canonical = std::fs::canonicalize(path)
            .map(|path| path.to_string_lossy().into_owned())
            .unwrap_or_default();
        Some(crate::backend_protocol::Buffer(canonical.into_bytes()))
    })
    .ok()
    .flatten()
    .map_or(std::ptr::null_mut(), |result| {
        Box::into_raw(Box::new(result))
    })
}

/// # Safety
/// Filesystem and path byte ranges must be readable; path is UTF-8.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_storage_eligible(
    valid: bool,
    ready: bool,
    filesystem: ExplorerCoreString,
    path: ExplorerCoreString,
) -> bool {
    std::panic::catch_unwind(|| {
        let Some(filesystem) = (unsafe { array(filesystem.data, filesystem.len) }) else {
            return false;
        };
        let Some(path) = (unsafe { array(path.data, path.len) }) else {
            return false;
        };
        let Ok(path) = std::str::from_utf8(path) else {
            return false;
        };
        storage_eligible(valid, ready, filesystem, path)
    })
    .unwrap_or(false)
}

/// # Safety
/// Mode must be a readable UTF-8 byte range.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_folder_mode_parse(mode: ExplorerCoreString) -> i32 {
    unsafe { array(mode.data, mode.len) }
        .and_then(parse_folder_mode)
        .map_or(-1, i32::from)
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_thumbnail_folder_mode_label(mode: i32) -> ExplorerCoreString {
    let label: &'static [u8] = match mode {
        1 => b"always",
        2 => b"on-open",
        _ => b"automatic",
    };
    ExplorerCoreString {
        data: label.as_ptr(),
        len: label.len(),
    }
}

// Direct images have a recognized tier but no cached thumbnail size.
pub(crate) fn preview_tier_pixels(tier: &[u8]) -> Option<u16> {
    match tier {
        b"normal" => Some(128),
        b"large" => Some(256),
        b"x-large" => Some(512),
        b"xx-large" => Some(1024),
        b"direct" => Some(0),
        _ => None,
    }
}

/// # Safety
/// Tier must point to readable bytes for this call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_tier(tier: ExplorerCoreString) -> u16 {
    unsafe { array(tier.data, tier.len) }
        .and_then(preview_tier_pixels)
        .unwrap_or_default()
}

/// # Safety
/// Tier must point to readable bytes for this call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_tier_recognized(tier: ExplorerCoreString) -> bool {
    unsafe { array(tier.data, tier.len) }
        .and_then(preview_tier_pixels)
        .is_some()
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_thumbnail_sync_candidate(tier: u16, bytes: i64) -> bool {
    tier != 0 && (1..=1024 * 1024).contains(&bytes)
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_thumbnail_sync_image(png: bool, width: i32, height: i32) -> bool {
    png && (1..=1024).contains(&width) && (1..=1024).contains(&height)
}

fn thumbnail_needs_downscale(
    original_width: i32,
    original_height: i32,
    requested_width: i32,
    requested_height: i32,
) -> bool {
    original_width >= 0
        && original_height >= 0
        && requested_width >= 0
        && requested_height >= 0
        && (original_width > requested_width || original_height > requested_height)
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_thumbnail_needs_downscale(
    original_width: i32,
    original_height: i32,
    requested_width: i32,
    requested_height: i32,
) -> bool {
    thumbnail_needs_downscale(
        original_width,
        original_height,
        requested_width,
        requested_height,
    )
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_thumbnail_decoded_cost(bytes: i64) -> i64 {
    (bytes.saturating_add(1023) / 1024).max(1)
}

#[derive(Clone, Copy)]
#[repr(C)]
pub struct ThumbnailSource {
    bytes: i64,
    remote: bool,
    limited: bool,
    directory: bool,
    symlink: bool,
    broken: bool,
}

fn thumbnail_source_unchanged(
    current: ThumbnailSource,
    previous: ThumbnailSource,
    same_modified: bool,
) -> bool {
    !current.remote
        && !current.limited
        && same_modified
        && current.bytes == previous.bytes
        && current.directory == previous.directory
        && current.symlink == previous.symlink
        && current.broken == previous.broken
}

#[repr(C)]
pub struct ThumbnailRefreshRow {
    path: ExplorerDirectoryKey,
    source: ThumbnailSource,
    modified: i64,
    has_modified: bool,
    has_preview: bool,
}

#[repr(C)]
pub struct ThumbnailCachePath {
    path: ExplorerDirectoryKey,
    local: bool,
    resource_file: bool,
}

unsafe fn cached_thumbnail_exists(value: ThumbnailCachePath) -> bool {
    if !value.local {
        return false;
    }
    let Ok(path) = (unsafe { value.path.units() }) else {
        return false;
    };
    if path.first() == Some(&u16::from(b':')) {
        return value.resource_file;
    }
    std::fs::metadata(String::from_utf16_lossy(path)).is_ok_and(|metadata| metadata.is_file())
}

/// # Safety
/// Row arrays and nested UTF-16 keys must be readable; output must contain
/// current_count writable slots and not overlap the inputs. Callbacks are
/// synchronous and must not mutate these arrays or unwind.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_refresh_plan(
    previous: *const ThumbnailRefreshRow,
    previous_count: usize,
    current: *const ThumbnailRefreshRow,
    current_count: usize,
    context: *mut c_void,
    tier: unsafe extern "C" fn(*mut c_void, bool, usize) -> u16,
    cached: unsafe extern "C" fn(*mut c_void, usize) -> ThumbnailCachePath,
    output: *mut usize,
) {
    // SAFETY: the adapter supplies aligned arrays of the specified lengths.
    let Some(previous) = (unsafe { array(previous, previous_count) }) else {
        return;
    };
    let Some(current) = (unsafe { array(current, current_count) }) else {
        return;
    };
    let mut by_path = HashMap::new();
    for (index, row) in previous
        .iter()
        .enumerate()
        .filter(|(_, row)| row.has_preview)
    {
        // SAFETY: nested keys borrow the rows' paths for the entire call.
        if let Some(path) = unsafe { array(row.path.data, row.path.len) } {
            // Match the previous QHash projection: the last row with a preview wins.
            by_path.insert(path, index);
        }
    }
    for (index, row) in current.iter().enumerate() {
        // SAFETY: nested keys and callback context remain live during planning.
        let retain = unsafe {
            array(row.path.data, row.path.len)
                .and_then(|path| by_path.get(path).copied())
                .filter(|&old_index| {
                    let old = &previous[old_index];
                    let same_modified = row.has_modified == old.has_modified
                        && (!row.has_modified || row.modified == old.modified);
                    thumbnail_source_unchanged(row.source, old.source, same_modified)
                        && (!row.has_preview
                            || (tier(context, true, old_index) > tier(context, false, index)
                                && cached_thumbnail_exists(cached(context, old_index))))
                })
        };
        // SAFETY: the caller supplies a distinct slot per current row.
        unsafe { output.add(index).write(retain.map_or(0, |old| old + 1)) };
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_thumbnail_preview_allowed(
    remote: bool,
    directory: bool,
    broken: bool,
) -> bool {
    !remote && !directory && !broken
}

/// Returns 1 to queue a file, 2 to traverse a directory, and 0 to skip it.
#[unsafe(no_mangle)]
pub extern "C" fn explorer_thumbnail_scan_entry(
    directory: bool,
    file: bool,
    readable: bool,
    symlink: bool,
    supported: bool,
    prepared: bool,
) -> u8 {
    if symlink {
        return 0;
    }
    if directory {
        2
    } else if file && readable && supported && prepared {
        1
    } else {
        0
    }
}

fn scan_rescan_deadline(now: i64, rescan_ms: i32) -> i64 {
    now.saturating_add(i64::from(rescan_ms.max(100)))
}

/// # Safety
/// The URL bytes must be readable during the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_decoded_key(
    url: ExplorerCoreString,
    bytes: i64,
    modified: i64,
    width: i32,
    height: i32,
) -> *mut crate::backend_protocol::Buffer {
    use crate::backend_protocol::{Buffer, owned};
    let mut output = unsafe { array(url.data, url.len) }
        .unwrap_or_default()
        .to_vec();
    output.extend_from_slice(format!("|{bytes}:{modified}|{width}x{height}").as_bytes());
    owned(Some(Buffer(output)))
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_thumbnail_cache_budget(kib: i32) -> i32 {
    kib.max(0)
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_thumbnail_cache_admit(cost: i64, budget: i64) -> bool {
    cost <= budget
}

type ThumbnailCacheEvicted = unsafe extern "C" fn(*mut c_void, ExplorerCoreString);

unsafe fn thumbnail_cache_remove_evictions(
    evicted: Vec<String>,
    context: *mut c_void,
    remove: ThumbnailCacheEvicted,
) {
    for key in evicted {
        // SAFETY: the adapter removes the matching Qt image synchronously.
        unsafe { remove(context, scan_string(&key)) };
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_thumbnail_decoded_cache_new() -> *mut ThumbnailDecodedCache {
    Box::into_raw(Box::default())
}

/// # Safety
/// `cache` is null or a live cache handle consumed exactly once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_decoded_cache_free(cache: *mut ThumbnailDecodedCache) {
    if !cache.is_null() {
        drop(unsafe { Box::from_raw(cache) });
    }
}

/// # Safety
/// The handle is live. Eviction callbacks are synchronous and must not unwind.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_decoded_cache_set_budget(
    cache: &mut ThumbnailDecodedCache,
    budget: i64,
    context: *mut c_void,
    remove: ThumbnailCacheEvicted,
) {
    let run =
        || unsafe { thumbnail_cache_remove_evictions(cache.set_budget(budget), context, remove) };
    let _ = std::panic::catch_unwind(std::panic::AssertUnwindSafe(run));
}

/// # Safety
/// The key bytes and handle remain live through the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_decoded_cache_touch(
    cache: &mut ThumbnailDecodedCache,
    key: ExplorerCoreString,
) -> bool {
    let Some(bytes) = (unsafe { array(key.data, key.len) }) else {
        return false;
    };
    let Ok(key) = std::str::from_utf8(bytes) else {
        return false;
    };
    cache.touch(key)
}

/// # Safety
/// The key bytes and handle remain live through the call. Eviction callbacks
/// are synchronous and must not unwind.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_decoded_cache_insert(
    cache: &mut ThumbnailDecodedCache,
    key: ExplorerCoreString,
    cost: i64,
    context: *mut c_void,
    remove: ThumbnailCacheEvicted,
) -> bool {
    let Some(bytes) = (unsafe { array(key.data, key.len) }) else {
        return false;
    };
    let Ok(key) = std::str::from_utf8(bytes) else {
        return false;
    };
    let run = || {
        if cost > cache.budget || cost <= 0 {
            return false;
        }
        unsafe {
            thumbnail_cache_remove_evictions(cache.insert(key.to_owned(), cost), context, remove)
        };
        true
    };
    std::panic::catch_unwind(std::panic::AssertUnwindSafe(run)).unwrap_or(false)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[cfg(target_os = "linux")]
    #[test]
    fn mountinfo_selects_deepest_mount_and_decodes_escaped_names() {
        let mountinfo = b"1 0 0:1 / / rw - ext4 /dev/a rw\n\
            2 1 0:2 / /mnt/space\\040name rw - btrfs /dev/b rw\n\
            3 2 0:3 / /mnt/space\\040name/nested rw - nfs server rw\n\
            4 1 0:4 / /mnt/space\\040name2 rw - xfs /dev/c rw\n\
            5 1 0:5 / /mnt/stack rw - ext4 /dev/d rw\n\
            6 1 0:6 / /mnt/stack rw - overlay overlay rw\n";
        assert_eq!(
            mount_filesystem(mountinfo, std::path::Path::new("/mnt/space name/nested/a")),
            Some(b"nfs".to_vec())
        );
        assert_eq!(
            mount_filesystem(mountinfo, std::path::Path::new("/mnt/space name/a")),
            Some(b"btrfs".to_vec())
        );
        assert_eq!(
            mount_filesystem(mountinfo, std::path::Path::new("/mnt/space name20")),
            Some(b"ext4".to_vec())
        );
        assert_eq!(
            mount_filesystem(mountinfo, std::path::Path::new("/mnt/stack/file")),
            Some(b"overlay".to_vec())
        );
    }

    #[test]
    fn storage_eligibility_requires_valid_ready_supported_existing_storage() {
        let dir = tempfile::tempdir().unwrap();
        let path = dir.path().to_str().unwrap();
        assert!(!storage_eligible(false, true, b"ext4", path));
        assert!(!storage_eligible(true, false, b"ext4", path));
        assert!(!storage_eligible(true, true, b"nfs", path));
        #[cfg(target_os = "linux")]
        {
            use std::os::unix::fs::MetadataExt;
            assert!(!storage_eligible(
                true,
                true,
                b"ext4",
                &format!("{path}/missing")
            ));
            let device = std::fs::metadata(path).unwrap().dev();
            let major = (((device >> 8) & 0xfff) | ((device >> 32) & 0xfffff000)) as u32;
            let minor = ((device & 0xff) | ((device >> 12) & 0xffffff00)) as u32;
            assert_eq!(
                storage_eligible(true, true, b"ext4", path),
                explorer_thumbnail_fixed_device(major, minor)
            );
        }
    }

    #[test]
    fn folder_modes_are_exact_and_round_trip() {
        assert_eq!(parse_folder_mode(b"automatic"), Some(0));
        assert_eq!(parse_folder_mode(b"always"), Some(1));
        assert_eq!(parse_folder_mode(b"on-open"), Some(2));
        assert_eq!(parse_folder_mode(b" Always "), None);
        for expected in 0..=2 {
            let label = explorer_thumbnail_folder_mode_label(expected);
            assert_eq!(
                parse_folder_mode(unsafe { array(label.data, label.len) }.unwrap()),
                Some(expected as u8)
            );
        }
    }

    #[test]
    fn folder_observation_requires_absolute_real_directory_on_eligible_storage() {
        let mut calls = Vec::new();
        let mut fact = |kind| {
            calls.push(kind);
            match kind {
                FolderFact::Absolute | FolderFact::Directory | FolderFact::Storage => true,
                FolderFact::Symlink => false,
            }
        };
        assert!(folder_observation_eligible(&mut fact, true));
        assert_eq!(
            calls,
            [
                FolderFact::Absolute,
                FolderFact::Symlink,
                FolderFact::Directory,
                FolderFact::Storage
            ]
        );

        calls.clear();
        let mut fact = |kind| {
            calls.push(kind);
            kind == FolderFact::Absolute || kind == FolderFact::Symlink
        };
        assert!(!folder_observation_eligible(&mut fact, true));
        assert_eq!(calls, [FolderFact::Absolute, FolderFact::Symlink]);

        calls.clear();
        let mut fact = |kind| {
            calls.push(kind);
            false
        };
        assert!(!folder_observation_eligible(&mut fact, true));
        assert_eq!(calls, [FolderFact::Absolute]);

        calls.clear();
        let mut fact = |kind| {
            calls.push(kind);
            true
        };
        assert!(!folder_observation_eligible(&mut fact, false));
        assert!(calls.is_empty());
    }

    #[test]
    fn folder_mode_request_requires_valid_mode_and_eligible_directory() {
        let mut calls = Vec::new();
        let mut fact = |kind| {
            calls.push(kind);
            match kind {
                FolderFact::Directory | FolderFact::Storage => true,
                FolderFact::Symlink => false,
                FolderFact::Absolute => false,
            }
        };
        assert_eq!(folder_mode_request(b"always", &mut fact), Some(1));
        assert_eq!(
            calls,
            [
                FolderFact::Directory,
                FolderFact::Symlink,
                FolderFact::Storage
            ]
        );

        calls.clear();
        let mut fact = |kind| {
            calls.push(kind);
            kind == FolderFact::Directory || kind == FolderFact::Symlink
        };
        assert_eq!(folder_mode_request(b"always", &mut fact), None);
        assert_eq!(calls, [FolderFact::Directory, FolderFact::Symlink]);

        calls.clear();
        let mut fact = |kind| {
            calls.push(kind);
            false
        };
        assert_eq!(folder_mode_request(b"Always", &mut fact), None);
        assert!(calls.is_empty());

        calls.clear();
        let mut fact = |kind| {
            calls.push(kind);
            false
        };
        assert_eq!(folder_mode_request(b"always", &mut fact), None);
        assert_eq!(calls, [FolderFact::Directory]);
    }

    #[test]
    fn filesystem_scan_filters_hidden_links_and_disabled_children() {
        use std::fs;
        let dir = tempfile::tempdir().unwrap();
        let root = dir.path();
        fs::create_dir(root.join("allowed")).unwrap();
        fs::create_dir(root.join("excluded")).unwrap();
        fs::write(root.join("allowed/photo.PNG"), b"image").unwrap();
        fs::write(root.join("allowed/.hidden.png"), b"image").unwrap();
        fs::write(root.join("allowed/document.txt"), b"text").unwrap();
        fs::write(root.join("excluded/private.png"), b"image").unwrap();
        #[cfg(unix)]
        std::os::unix::fs::symlink(root.join("allowed"), root.join("alias")).unwrap();
        let root = root.to_str().unwrap();
        let excluded = format!("{root}/excluded");
        let found = scan_files(
            root,
            "",
            &[root.into()],
            0,
            |_| true,
            |path| if path.starts_with(&excluded) { 2 } else { 0 },
            |_| true,
            || false,
        );
        assert_eq!(found.files.len(), 1);
        assert_eq!(found.files[0].0, format!("{root}/allowed/photo.PNG"));
        assert_eq!(found.next, 0);
    }

    #[test]
    fn filesystem_scan_respects_readability_storage_and_cancellation() {
        let dir = tempfile::tempdir().unwrap();
        let root = dir.path().to_str().unwrap();
        std::fs::write(dir.path().join("readable.png"), b"x").unwrap();
        std::fs::write(dir.path().join("unreadable.png"), b"x").unwrap();
        let scan = |local, cancelled| {
            scan_files(
                root,
                "",
                &[root.into()],
                0,
                move |_| local,
                |_| 0,
                |path| !path.ends_with("unreadable.png"),
                move || cancelled,
            )
        };
        let result = scan(true, false);
        assert_eq!(result.files.len(), 1);
        assert!(result.files[0].0.ends_with("readable.png"));
        assert!(scan(false, false).files.is_empty());
        assert!(scan(true, true).files.is_empty());
    }

    #[test]
    fn filesystem_scan_rotates_through_large_candidate_windows() {
        let dir = tempfile::tempdir().unwrap();
        for i in 0..513 {
            std::fs::write(dir.path().join(format!("{i:04}.png")), b"x").unwrap();
        }
        let root = dir.path().to_str().unwrap();
        let scan = |offset| {
            scan_files(
                root,
                "",
                &[root.into()],
                offset,
                |_| true,
                |_| 0,
                |_| true,
                || false,
            )
        };
        let first = scan(0);
        assert_eq!(first.files.len(), 512);
        assert_eq!(first.next, 512);
        let second = scan(first.next);
        assert_eq!(second.files.len(), 512);
        assert_eq!(second.next, 511);
        let first_paths: std::collections::HashSet<_> = first.files.iter().map(|f| &f.0).collect();
        assert_eq!(
            second
                .files
                .iter()
                .filter(|f| !first_paths.contains(&f.0))
                .count(),
            1
        );
    }

    #[test]
    fn preparation_work_gates_foreground_idle_scan_and_request_lifecycle() {
        let mut work = ThumbnailPreparationWork::default();
        assert!(!work.ready(false, 100, 100));
        assert!(work.set_enabled(true));
        assert!(work.ready(false, 100, 100));
        assert!(!work.ready(true, 100, 100));
        assert!(!work.ready(false, 99, 100));
        assert!(work.begin_scan());
        assert!(!work.ready(false, 100, 100));
        assert!(work.finish_scan());
        assert!(work.set_foreground_busy(true));
        assert!(!work.ready(false, 100, 100));
        assert!(work.set_foreground_busy(false));
        assert!(work.begin_request());
        work.bind_request(7);
        assert!(!work.ready(false, 100, 100));
        assert!(!work.finish_request(6));
        assert!(!work.ready(false, 100, 100));
        assert!(work.finish_request(7));
        assert!(work.ready(false, 100, 100));
        assert!(work.set_enabled(false));
        assert!(!work.ready(false, 100, 100));
    }

    #[test]
    fn preparation_work_ignores_zero_and_duplicate_request_starts() {
        let mut work = ThumbnailPreparationWork::default();
        assert!(work.set_enabled(true));
        assert!(work.begin_request());
        work.bind_request(0);
        assert!(work.ready(false, 100, 100));
        assert!(work.begin_request());
        work.bind_request(12);
        assert!(!work.begin_request());
        assert!(!work.finish_request(13));
        assert!(work.finish_request(12));
    }

    #[test]
    fn preparation_work_tracks_scan_lifecycle_without_changing_delay() {
        let mut work = ThumbnailPreparationWork::default();
        assert!(!work.finish_scan());
        assert_eq!(work.delay(40), 0);
        assert!(work.set_enabled(true));
        assert_eq!(work.delay(40), 40);
        assert_eq!(work.delay(0), 10);
        assert!(work.begin_scan());
        assert!(!work.ready(false, 100, 100));
        assert_eq!(work.delay(40), 40);
        assert!(!work.begin_scan());
        assert!(work.set_enabled(false));
        assert!(work.set_enabled(true));
        assert!(!work.ready(false, 100, 100));
        assert!(!work.begin_scan());
        assert!(!unsafe { explorer_thumbnail_work_accept_scan(&work, true) });
        assert!(work.finish_scan());
        assert!(!work.finish_scan());
        assert!(work.ready(false, 100, 100));
    }

    #[test]
    fn scan_keeps_breadth_first_order_and_excludes_the_thumbnail_cache() {
        let key = |path: &str| path.encode_utf16().collect::<Vec<_>>();
        let mut scan = ThumbnailScan::new(
            &key("/photos"),
            key("/photos/cache"),
            vec![key("/photos/prepared")],
        )
        .unwrap();
        assert_eq!(scan.next(), key("/photos"));
        scan.push(&key("/photos/cache"));
        scan.push(&key("/photos/one"));
        scan.push(&key("/photos/two"));
        assert_eq!(scan.next(), key("/photos/one"));
        scan.push(&key("/photos/one/child"));
        assert_eq!(scan.next(), key("/photos/two"));
        assert_eq!(scan.next(), key("/photos/one/child"));
        assert!(scan.next().is_empty());
        assert!(scan.prepared(&key("/photos/prepared/file"), 0));
        assert!(!scan.prepared(&key("/photos/prepared2/file"), 0));
        assert!(!scan.prepared(&key("/photos/prepared/file"), 2));
        assert!(!scan.prepared(&key("/photos/cache/file"), 1));
    }

    #[test]
    fn scan_does_not_descend_or_visit_beyond_the_configured_limits() {
        let mut scan = ThumbnailScan::new(&[1], Vec::new(), Vec::new()).unwrap();
        let limits = explorer_thumbnail_limits();
        for depth in 0..=limits.depth {
            assert_eq!(scan.next(), &[1]);
            assert_eq!(scan.active.1, depth);
            scan.push(&[1]);
        }
        assert!(scan.next().is_empty());
        for _ in 0..limits.visited {
            assert!(scan.visit());
        }
        assert!(!scan.visit());
    }

    #[test]
    fn batch_skips_ineligible_and_over_budget_paths_and_preserves_the_tail() {
        unsafe extern "C" fn candidate(context: *mut std::ffi::c_void, i: usize) -> usize {
            unsafe { *context.cast::<usize>().add(i) }
        }
        let mut lengths = [0usize, 262_111, 40, 1, 1, 1, 1, 1, 1];
        let mut indices = [0; 4];
        let plan = unsafe {
            explorer_thumbnail_batch(
                lengths.len(),
                Some(candidate),
                lengths.as_mut_ptr().cast(),
                indices.as_mut_ptr(),
            )
        };
        assert_eq!(&indices[..plan.count], &[1, 3, 4]);
        assert_eq!(plan.consumed, lengths.len());
        lengths.fill(1);
        let plan = unsafe {
            explorer_thumbnail_batch(
                lengths.len(),
                Some(candidate),
                lengths.as_mut_ptr().cast(),
                indices.as_mut_ptr(),
            )
        };
        assert_eq!(indices, [0, 1, 2, 3]);
        assert_eq!((plan.count, plan.consumed), (4, 4));
    }

    #[test]
    fn preparation_queue_batches_in_order_consumes_rejections_and_guards_reentrancy() {
        let mut work = ThumbnailPreparationWork::default();
        let paths = ["/one", "/reject", "/two", "/three"];
        for path in paths {
            let units: Vec<u16> = path.encode_utf16().collect();
            work.push_candidate(&units);
        }
        let revision = work.candidates_revision;
        assert!(work.begin_batch(revision));
        assert!(work.batch_step(revision, 4));
        assert!(work.batch_step(revision, 0));
        assert!(work.batch_step(revision, 4));
        assert!(!work.batch_step(revision, 4));
        assert_eq!(work.batch_selected(revision, 0), Some(0));
        assert_eq!(work.batch_selected(revision, 1), Some(2));
        assert_eq!(work.batch_selected(revision, 2), Some(3));
        let plan = work.finish_batch(revision).unwrap();
        assert_eq!((plan.count, plan.consumed), (3, 4));
        assert!(work.candidates.is_empty());
        assert!(work.begin_batch(work.candidates_revision));
        assert!(work.finish_batch(work.candidates_revision).is_some());

        assert!(work.set_enabled(true));
        work.push_candidate(&[0xd800, b'x' as u16]);
        assert_eq!(work.candidates[0], [0xd800, b'x' as u16]);
        let stale = work.candidates_revision;
        assert!(work.set_enabled(false));
        assert!(work.candidates.is_empty());
        assert!(!work.begin_batch(stale));
    }

    #[test]
    fn preparation_queue_stops_policy_queries_at_batch_limit_after_rejections_and_byte_budget() {
        let mut work = ThumbnailPreparationWork::default();
        for index in 0..12 {
            work.push_candidate(&[u16::try_from(index + 1).unwrap()]);
        }
        let revision = work.candidates_revision;
        assert!(work.begin_batch(revision));
        let costs = [0, 262_137, 1, 1, 1, 1, 1, 1];
        let mut queried = 0;
        let mut has_more = true;
        while queried < costs.len() && has_more {
            has_more = work.batch_step(revision, costs[queried]);
            queried += 1;
        }
        assert_eq!(
            queried, 6,
            "rejections are consumed, and policy stops at the fourth selected item"
        );
        assert_eq!(work.batch_indices, [2, 3, 4, 5]);
        assert_eq!(work.batch_consumed, 6);
    }

    #[test]
    fn decoded_image_bounds_keep_policy_separate_from_qt() {
        assert!(explorer_thumbnail_sync_candidate(256, 1024 * 1024));
        assert!(!explorer_thumbnail_sync_candidate(0, 512));
        assert!(!explorer_thumbnail_sync_image(true, 1025, 100));
    }

    #[test]
    fn downscale_policy_requires_valid_sizes_and_an_oversized_dimension() {
        assert!(thumbnail_needs_downscale(2048, 1024, 1024, 1024));
        assert!(thumbnail_needs_downscale(1024, 2048, 1024, 1024));
        assert!(!thumbnail_needs_downscale(512, 256, 1024, 1024));
        assert!(!thumbnail_needs_downscale(-1, 256, 1024, 1024));
        assert!(!thumbnail_needs_downscale(512, 256, 1024, -1));
    }

    #[test]
    fn decoded_cache_matches_qcache_lru_hits_and_budget_changes() {
        let mut cache = ThumbnailDecodedCache::default();
        assert!(cache.set_budget(3).is_empty());
        assert!(cache.insert("a".into(), 1).is_empty());
        assert!(cache.insert("b".into(), 1).is_empty());
        assert!(cache.insert("c".into(), 1).is_empty());
        assert!(cache.touch("a"));
        assert_eq!(cache.insert("d".into(), 2), ["b", "c"]);
        assert_eq!(cache.set_budget(1), ["a", "d"]);
        assert!(!cache.touch("d"));
    }

    #[test]
    fn decoded_cache_rejects_over_budget_entries_and_preserves_exact_costs() {
        let mut cache = ThumbnailDecodedCache::default();
        cache.set_budget(2);
        assert!(cache.insert("large".into(), 3).is_empty());
        assert_eq!(cache.cost, 0);
        cache.insert("a".into(), 2);
        assert_eq!(cache.insert("b".into(), 1), ["a"]);
        assert_eq!(cache.cost, 1);
    }

    #[test]
    fn decoded_cache_replacing_a_key_updates_cost_without_duplicate_lru_nodes() {
        let mut cache = ThumbnailDecodedCache::default();
        cache.set_budget(3);
        assert!(cache.insert("same".into(), 2).is_empty());
        assert!(cache.insert("same".into(), 1).is_empty());
        assert_eq!(cache.entries.len(), 1);
        assert_eq!(cache.cost, 1);
        assert_eq!(cache.insert("other".into(), 3), ["same"]);
        assert_eq!(cache.entries.len(), 1);
        assert_eq!(cache.cost, 3);
    }

    #[test]
    fn a_root_that_leaves_the_plan_loses_its_saved_cursor() {
        let mut folders = ThumbnailFolders::default();
        let root = [u16::from(b'a')];
        let other = [u16::from(b'b')];
        folders.scans.insert(root.to_vec(), (110, 17));

        assert_eq!(folders.schedule(&[&root, &other], 100, 100).plan.index, 1);
        assert_eq!(folders.schedule(&[&root], 110, 100).offset, 17);
        folders.schedule(&[&other], 120, 100);
        let returned = folders.schedule(&[&root], 130, 100);
        assert_eq!((returned.plan.index, returned.offset), (0, 0));
    }

    #[test]
    fn refresh_keeps_last_preview_for_duplicate_path_but_rejects_a_changed_timestamp() {
        extern "C" fn tier(_: *mut c_void, _: bool, _: usize) -> u16 {
            0
        }
        extern "C" fn cached(_: *mut c_void, _: usize) -> ThumbnailCachePath {
            ThumbnailCachePath {
                path: ExplorerDirectoryKey {
                    data: std::ptr::null(),
                    len: 0,
                },
                local: false,
                resource_file: false,
            }
        }

        let path = [u16::from(b'x')];
        let row = |has_modified, has_preview| ThumbnailRefreshRow {
            path: ExplorerDirectoryKey {
                data: path.as_ptr(),
                len: path.len(),
            },
            source: ThumbnailSource {
                bytes: 1,
                remote: false,
                limited: false,
                directory: false,
                symlink: false,
                broken: false,
            },
            modified: 0,
            has_modified,
            has_preview,
        };
        let previous = [row(false, true), row(false, true), row(false, false)];
        let current = [row(false, false), row(true, false)];
        let mut plan = [0; 2];
        // SAFETY: inputs, nested paths, and separate output all live through the call.
        unsafe {
            explorer_thumbnail_refresh_plan(
                previous.as_ptr(),
                previous.len(),
                current.as_ptr(),
                current.len(),
                std::ptr::null_mut(),
                tier,
                cached,
                plan.as_mut_ptr(),
            );
        }
        assert_eq!(plan, [2, 0]);
    }
}
