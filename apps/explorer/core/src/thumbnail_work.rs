//! Background scan and decoded thumbnail decisions shared by Qt adapters.
use crate::backend_protocol::array;
use crate::{ExplorerCoreString, directory_index_ffi::ExplorerDirectoryKey};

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
        "jpg jpeg png gif bmp webp svg avif heic heif tiff tif tga ico psd jxl exr dds ppm pbm pgm pdf mp4 mkv avi mov webm flv wmv m4v ts 3gp ogv rm rmvb vob divx f4v m2ts mts mpg mpeg asf m2v h264 h265 hevc"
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

/// # Safety
/// Deadlines must refer to count readable signed 64-bit values in root order.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_schedule(
    deadlines: *const i64,
    count: usize,
    now: i64,
    rescan: i32,
) -> ThumbnailSchedule {
    let deadlines = unsafe { array(deadlines, count) }.unwrap_or_default();
    let index = deadlines
        .iter()
        .enumerate()
        .filter(|(_, time)| **time <= now)
        .min_by_key(|(_, time)| *time)
        .map_or(count, |(index, _)| index);
    let delay = deadlines
        .iter()
        .map(|time| time.saturating_sub(now).max(10))
        .fold(i64::from(rescan.clamp(100, 60_000)), i64::min) as i32;
    ThumbnailSchedule { index, delay }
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

/// # Safety
/// Tier must point to readable bytes for this call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_thumbnail_tier(tier: ExplorerCoreString) -> u16 {
    match unsafe { array(tier.data, tier.len) }.unwrap_or_default() {
        b"normal" => 128,
        b"large" => 256,
        b"x-large" => 512,
        b"xx-large" => 1024,
        _ => 0,
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_thumbnail_sync_candidate(tier: u16, bytes: i64) -> bool {
    tier != 0 && (1..=1024 * 1024).contains(&bytes)
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_thumbnail_sync_image(png: bool, width: i32, height: i32) -> bool {
    png && (1..=1024).contains(&width) && (1..=1024).contains(&height)
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_thumbnail_decoded_cost(bytes: i64) -> i64 {
    (bytes.saturating_add(1023) / 1024).max(1)
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_thumbnail_preserve(
    same_source: bool,
    missing: bool,
    previous: u16,
    incoming: u16,
    previous_cached: bool,
) -> bool {
    same_source && (missing || (previous > incoming && previous_cached))
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_thumbnail_preview_allowed(
    remote: bool,
    directory: bool,
    broken: bool,
) -> bool {
    !remote && !directory && !broken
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

#[cfg(test)]
mod tests {
    use super::*;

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
    fn decoded_image_bounds_and_preview_replacement_keep_policy_separate_from_qt() {
        assert!(explorer_thumbnail_sync_candidate(256, 1024 * 1024));
        assert!(!explorer_thumbnail_sync_candidate(0, 512));
        assert!(!explorer_thumbnail_sync_image(true, 1025, 100));
        assert!(explorer_thumbnail_preserve(true, false, 512, 256, true));
        assert!(!explorer_thumbnail_preserve(true, false, 512, 256, false));
        assert!(!explorer_thumbnail_preserve(false, true, 512, 0, true));
    }
}
