use gio::prelude::*;
use rayon::prelude::*;
use serde::Serialize;
use std::collections::HashSet;
use std::fs::{self, File};
use std::io::Read;
use std::path::{Component, Path, PathBuf};
use std::process::{Command, Stdio};
use std::sync::OnceLock;
use std::time::{Duration, SystemTime};

use crate::json;
use crate::thumbnail_cache::{
    SourceVersion, ThumbnailTier, cache_candidates, canonical_uri, create_private_staging_file,
    private_directory, private_thumbnail_directories, read_failure_entry, read_valid_thumbnail,
    read_valid_thumbnail_header, thumbnail_root, tier_for_target, tier_path, write_failure_entry,
    write_standard_thumbnail,
};

pub(crate) const MAX_BATCH_ITEMS: usize = 32;
pub(crate) const MAX_BATCH_ARGUMENT_BYTES: usize = 262_144;
const THUMBNAIL_THREADS: usize = 4;
const RECENT_FILE_COOLDOWN: Duration = Duration::from_secs(3);

static THUMBNAIL_POOL: OnceLock<Result<rayon::ThreadPool, String>> = OnceLock::new();

pub(crate) trait ThumbnailGenerator: Sync {
    fn generate(&self, input: &Path, output: &Path, target: u32) -> Result<(), String>;
}

struct ProcessThumbnailGenerator;

impl ThumbnailGenerator for ProcessThumbnailGenerator {
    fn generate(&self, input: &Path, output: &Path, target: u32) -> Result<(), String> {
        let extension = input
            .extension()
            .and_then(|value| value.to_str())
            .map(|value| value.to_ascii_lowercase())
            .unwrap_or_default();
        let status = match file_media_type(input) {
            Some("pdf") => {
                let target = target.to_string();
                Command::new("pdftoppm")
                    .args(["-f", "1", "-l", "1", "-singlefile", "-scale-to"])
                    .arg(target)
                    .arg("-png")
                    .arg(input)
                    .stdout(Stdio::from(
                        File::create(output)
                            .map_err(|error| format!("create thumbnail output: {error}"))?,
                    ))
                    .status()
            }
            Some("video") => {
                let filter =
                    format!("scale={target}:{target}:force_original_aspect_ratio=decrease");
                Command::new("ffmpeg")
                    .args(["-y", "-ss", "00:00:00", "-i"])
                    .arg(input)
                    .args(["-vframes", "1", "-vf", &filter])
                    .arg(output)
                    .status()
            }
            Some("image") if extension == "svg" => {
                let density = target.to_string();
                let size = format!("{target}x{target}");
                Command::new("magick")
                    .args(["-background", "none", "-density"])
                    .arg(density)
                    .arg(input)
                    .args([
                        "-filter", "Lanczos", "-resize", &size, "-alpha", "Set", "-strip",
                    ])
                    .arg(output)
                    .status()
            }
            Some("image") => {
                let size = format!("{target}x{target}>");
                Command::new("magick")
                    .arg(input)
                    .args([
                        "-auto-orient",
                        "-strip",
                        "-filter",
                        "Lanczos",
                        "-define",
                        "filter:blur=0.92",
                        "-thumbnail",
                        &size,
                    ])
                    .arg(output)
                    .status()
            }
            Some("app-icon") => {
                // Read as data: an executable's icon is never obtained by running it.
                return astrea_file_icons::write_icon_png(input, target, output)
                    .map_err(|error| format!("extract application icon: {error}"));
            }
            _ => return Err("unsupported thumbnail input".to_string()),
        }
        .map_err(|error| format!("start thumbnail generator: {error}"))?;

        if status.success() {
            Ok(())
        } else {
            Err(format!("thumbnail generator failed: {}", input.display()))
        }
    }
}

#[derive(Serialize)]
struct ThumbnailItem {
    #[serde(rename = "filePath")]
    file_path: String,
    status: &'static str,
    #[serde(rename = "previewUrl")]
    preview_url: String,
    #[serde(rename = "cacheTier")]
    cache_tier: &'static str,
    #[serde(rename = "sourceVersion")]
    source_version: String,
    #[serde(skip_serializing_if = "Option::is_none")]
    retryable: Option<bool>,
    #[serde(rename = "retryAfterMs", skip_serializing_if = "Option::is_none")]
    retry_after_ms: Option<u64>,
    #[serde(skip_serializing_if = "Option::is_none")]
    reason: Option<&'static str>,
}

pub fn run_batch(args: &[String]) -> Result<(), String> {
    println!(
        "{}",
        run_batch_at(args, &ProcessThumbnailGenerator, None, SystemTime::now())?
    );
    Ok(())
}

pub(crate) fn batch(args: &[String]) -> Result<String, String> {
    run_batch_at(args, &ProcessThumbnailGenerator, None, SystemTime::now())
}

pub(crate) fn run_batch_with_generator(
    args: &[String],
    generator: &dyn ThumbnailGenerator,
    cache_override: Option<&Path>,
) -> Result<String, String> {
    run_batch_at(args, generator, cache_override, SystemTime::now())
}

pub(crate) fn run_batch_with_generator_at(
    args: &[String],
    generator: &dyn ThumbnailGenerator,
    cache_override: Option<&Path>,
    now: SystemTime,
) -> Result<String, String> {
    run_batch_at(args, generator, cache_override, now)
}

fn run_batch_at(
    args: &[String],
    generator: &dyn ThumbnailGenerator,
    cache_override: Option<&Path>,
    now: SystemTime,
) -> Result<String, String> {
    let target = args
        .first()
        .and_then(|value| value.parse::<u32>().ok())
        .filter(|value| *value > 0)
        .ok_or_else(|| "thumbnail target must be a positive integer".to_string())?;

    let mut paths = Vec::new();
    let mut seen = HashSet::new();
    let mut argument_bytes = args[0].len() + 1;
    for raw_path in args.iter().skip(1) {
        let path = PathBuf::from(raw_path);
        if !seen.insert(path.clone()) {
            continue;
        }
        if paths.len() >= MAX_BATCH_ITEMS {
            return Err(format!(
                "thumbnail batch exceeds {MAX_BATCH_ITEMS} unique paths"
            ));
        }
        argument_bytes = argument_bytes
            .saturating_add(raw_path.len())
            .saturating_add(1);
        if argument_bytes > MAX_BATCH_ARGUMENT_BYTES {
            return Err(format!(
                "thumbnail batch exceeds {MAX_BATCH_ARGUMENT_BYTES} argument bytes"
            ));
        }
        paths.push(path);
    }
    if paths.is_empty() {
        return Ok(batch_result_json(target, &[]));
    }

    let cache = match cache_override {
        Some(path) => path.to_path_buf(),
        None => thumbnail_root()?,
    };
    let pool = THUMBNAIL_POOL
        .get_or_init(|| {
            rayon::ThreadPoolBuilder::new()
                .num_threads(THUMBNAIL_THREADS)
                .build()
                .map_err(|error| format!("thumbnail worker pool: {error}"))
        })
        .as_ref()
        .map_err(Clone::clone)?;
    let items = pool.install(|| {
        paths
            .par_iter()
            .map(|path| process_item(path, target, &cache, generator, now))
            .collect::<Vec<_>>()
    });
    Ok(batch_result_json(target, &items))
}

fn process_item(
    path: &Path,
    target: u32,
    cache: &Path,
    generator: &dyn ThumbnailGenerator,
    now: SystemTime,
) -> ThumbnailItem {
    let file_path = path.to_string_lossy().into_owned();
    let unsupported = |source_version: String| ThumbnailItem {
        file_path: file_path.clone(),
        status: "unsupported",
        preview_url: String::new(),
        cache_tier: "fail",
        source_version,
        retryable: None,
        retry_after_ms: None,
        reason: None,
    };
    if is_remote_path(path) {
        return unsupported(String::new());
    }
    let metadata = match fs::metadata(path) {
        Ok(metadata) => metadata,
        Err(_) => return unsupported(String::new()),
    };
    if !metadata.is_file() || !is_previewable(path) {
        return unsupported(SourceVersion::from_metadata(&metadata).identity());
    }
    let version = SourceVersion::from_metadata(&metadata);
    let source_version = version.identity();
    let uri = match canonical_uri(path) {
        Ok(uri) => uri,
        Err(_) => {
            return ThumbnailItem {
                file_path,
                status: "failed",
                preview_url: String::new(),
                cache_tier: "fail",
                source_version,
                retryable: None,
                retry_after_ms: None,
                reason: None,
            };
        }
    };
    let requested_tier = tier_for_target(target);
    let mime = mime_for_path(path);
    if !source_is_readable(path) {
        return ThumbnailItem {
            file_path,
            status: "unavailable",
            preview_url: String::new(),
            cache_tier: requested_tier.directory_name(),
            source_version,
            retryable: Some(false),
            retry_after_ms: None,
            reason: Some("unreadable"),
        };
    }
    if is_inside_thumbnail_cache(path, cache) {
        return ThumbnailItem {
            file_path,
            status: "direct",
            preview_url: preview_url_identity(path, &source_version, "direct"),
            cache_tier: "direct",
            source_version,
            retryable: None,
            retry_after_ms: None,
            reason: None,
        };
    }
    let gio_snapshot = gio_thumbnail_snapshot(path);
    for (tier, candidate) in cache_candidates(cache, &uri, requested_tier) {
        if read_valid_thumbnail(&candidate, &uri, version, mime).is_ok() {
            return ready_item(&file_path, &candidate, tier, source_version);
        }
        if let Some(gio_candidate) = gio_snapshot
            .as_ref()
            .and_then(|snapshot| snapshot.path_for(tier))
        {
            if read_valid_thumbnail(&gio_candidate, &uri, version, mime).is_ok() {
                return ready_item(&file_path, &gio_candidate, tier, source_version);
            }
        }
    }

    let failure_path = tier_path(cache, ThumbnailTier::Fail, &uri);
    if read_failure_entry(&failure_path, &uri, version).is_ok()
        || gio_snapshot
            .as_ref()
            .is_some_and(|snapshot| snapshot.failure_is_valid(requested_tier))
    {
        return ThumbnailItem {
            file_path,
            status: "failed",
            preview_url: String::new(),
            cache_tier: "fail",
            source_version,
            retryable: None,
            retry_after_ms: None,
            reason: None,
        };
    }
    if let Some(retry_after_ms) = recent_retry_after_ms(&metadata, now) {
        return ThumbnailItem {
            file_path,
            status: "deferred",
            preview_url: String::new(),
            cache_tier: requested_tier.directory_name(),
            source_version,
            retryable: Some(true),
            retry_after_ms: Some(retry_after_ms),
            reason: Some("recently-modified"),
        };
    }

    let destination = tier_path(cache, requested_tier, &uri);
    let raw = destination.parent().unwrap_or(cache).join(format!(
        ".{}.raw-{}.png",
        crate::thumbnail_cache::cache_filename(&uri),
        std::process::id()
    ));
    let destination_parent = destination.parent().unwrap_or(cache);
    if private_thumbnail_directories(cache, requested_tier).is_err()
        || private_directory(destination_parent).is_err()
    {
        return failed_item(&file_path, source_version);
    }
    let _ = fs::remove_file(&raw);
    if create_private_staging_file(&raw).is_err() {
        return failed_item(&file_path, source_version);
    }
    let generated = generator.generate(path, &raw, requested_tier.max_pixels());
    let result = match generated {
        Ok(()) => write_standard_thumbnail(&raw, &destination, &uri, version, mime)
            .map(|()| {
                ready_item(
                    &file_path,
                    &destination,
                    requested_tier,
                    source_version.clone(),
                )
            })
            .unwrap_or_else(|_| failed_item(&file_path, source_version.clone())),
        Err(_) => failed_item(&file_path, source_version.clone()),
    };
    let _ = fs::remove_file(&raw);
    if result.status == "failed" {
        let _ = write_failure_entry(cache, &uri, version);
    }
    result
}

fn ready_item(
    file_path: &str,
    thumbnail: &Path,
    tier: ThumbnailTier,
    source_version: String,
) -> ThumbnailItem {
    ThumbnailItem {
        file_path: file_path.to_string(),
        status: "ready",
        preview_url: preview_url_identity(thumbnail, &source_version, tier.directory_name()),
        cache_tier: tier.directory_name(),
        source_version,
        retryable: None,
        retry_after_ms: None,
        reason: None,
    }
}

fn failed_item(file_path: &str, source_version: String) -> ThumbnailItem {
    ThumbnailItem {
        file_path: file_path.to_string(),
        status: "failed",
        preview_url: String::new(),
        cache_tier: "fail",
        source_version,
        retryable: None,
        retry_after_ms: None,
        reason: None,
    }
}

fn source_is_readable(path: &Path) -> bool {
    let Ok(mut file) = File::open(path) else {
        return false;
    };
    let mut probe = [0_u8; 1];
    file.read(&mut probe).is_ok()
}

fn batch_result_json(target: u32, items: &[ThumbnailItem]) -> String {
    serde_json::json!({
        "ok": true,
        "operation": "thumbnail-batch",
        "targetPx": target,
        "items": items,
    })
    .to_string()
}

fn preview_url_identity(path: &Path, source_version: &str, tier: &str) -> String {
    format!(
        "{}?sourceVersion={}&cacheTier={}",
        json::file_url(path),
        source_version.replace(':', "%3A"),
        tier
    )
}

const GIO_THUMBNAIL_TIERS: [(&str, &str, &str); 4] = [
    (
        "thumbnail::path-normal",
        "thumbnail::is-valid-normal",
        "thumbnail::failed-normal",
    ),
    (
        "thumbnail::path-large",
        "thumbnail::is-valid-large",
        "thumbnail::failed-large",
    ),
    (
        "thumbnail::path-xlarge",
        "thumbnail::is-valid-xlarge",
        "thumbnail::failed-xlarge",
    ),
    (
        "thumbnail::path-xxlarge",
        "thumbnail::is-valid-xxlarge",
        "thumbnail::failed-xxlarge",
    ),
];

struct GioThumbnailSnapshot {
    paths: [Option<PathBuf>; 4],
    valid: [bool; 4],
    failed: [bool; 4],
}

impl GioThumbnailSnapshot {
    fn path_for(&self, tier: ThumbnailTier) -> Option<PathBuf> {
        let index = match tier {
            ThumbnailTier::Normal => 0,
            ThumbnailTier::Large => 1,
            ThumbnailTier::XLarge => 2,
            ThumbnailTier::XXLarge => 3,
            ThumbnailTier::Fail => return None,
        };
        if self.valid[index] {
            self.paths[index].clone()
        } else {
            None
        }
    }

    fn failure_is_valid(&self, tier: ThumbnailTier) -> bool {
        let index = match tier {
            ThumbnailTier::Normal => 0,
            ThumbnailTier::Large => 1,
            ThumbnailTier::XLarge => 2,
            ThumbnailTier::XXLarge => 3,
            ThumbnailTier::Fail => return false,
        };
        self.valid[index] && self.failed[index]
    }
}

fn gio_thumbnail_snapshot(path: &Path) -> Option<GioThumbnailSnapshot> {
    let attributes = GIO_THUMBNAIL_TIERS
        .iter()
        .flat_map(|(path_attribute, valid_attribute, failed_attribute)| {
            [*path_attribute, *valid_attribute, *failed_attribute]
        })
        .collect::<Vec<_>>()
        .join(",");
    let info = gio::File::for_path(path)
        .query_info(
            &attributes,
            gio::FileQueryInfoFlags::NONE,
            None::<&gio::Cancellable>,
        )
        .ok()?;
    let mut paths = std::array::from_fn(|_| None);
    let mut valid = [false; 4];
    let mut failed = [false; 4];
    for (index, (path_attribute, valid_attribute, failed_attribute)) in
        GIO_THUMBNAIL_TIERS.iter().enumerate()
    {
        valid[index] = info.boolean(valid_attribute);
        failed[index] = info.boolean(failed_attribute);
        paths[index] = info
            .attribute_byte_string(path_attribute)
            .map(|value| PathBuf::from(value.as_str()));
    }
    Some(GioThumbnailSnapshot {
        paths,
        valid,
        failed,
    })
}

fn is_inside_thumbnail_cache(path: &Path, cache: &Path) -> bool {
    let lexical = lexical_absolute_path(path)
        .zip(lexical_absolute_path(cache))
        .is_some_and(|(path, cache)| path.starts_with(cache));
    let physical = fs::canonicalize(path)
        .ok()
        .zip(fs::canonicalize(cache).ok())
        .is_some_and(|(path, cache)| path.starts_with(cache));
    lexical || physical
}

fn lexical_absolute_path(path: &Path) -> Option<PathBuf> {
    let absolute = if path.is_absolute() {
        path.to_path_buf()
    } else {
        std::env::current_dir().ok()?.join(path)
    };
    let mut normalized = PathBuf::new();
    for component in absolute.components() {
        match component {
            Component::Prefix(prefix) => normalized.push(prefix.as_os_str()),
            Component::RootDir => normalized.push(component.as_os_str()),
            Component::CurDir => {}
            Component::ParentDir => {
                let _ = normalized.pop();
            }
            Component::Normal(value) => normalized.push(value),
        }
    }
    Some(normalized)
}

fn recent_retry_after_ms(metadata: &fs::Metadata, now: SystemTime) -> Option<u64> {
    let Ok(modified) = metadata.modified() else {
        return None;
    };
    let age = now.duration_since(modified).unwrap_or_default();
    if age >= RECENT_FILE_COOLDOWN {
        return None;
    }
    let remaining = RECENT_FILE_COOLDOWN.saturating_sub(age).as_millis();
    Some(remaining.clamp(1, u64::MAX as u128) as u64)
}

pub fn preview_url(path: &Path, is_dir: bool, modified_ms: i64, size: u64) -> String {
    if is_dir {
        return String::new();
    }
    if is_svg(path) || file_media_type(path) == Some("image") {
        let version = SourceVersion {
            modified_secs: modified_ms.div_euclid(1000),
            size,
        };
        return preview_url_identity(path, &version.identity(), "direct");
    }
    String::new()
}

/// Returns the first valid cached XDG thumbnail tier (large, x-large, normal, then xx-large).
/// Validity is checked from the PNG header only, so the listing stays cheap. Returns the tier name and preview URL.
pub(crate) fn listing_cached_preview(
    root: &Path,
    path: &Path,
    modified_ms: i64,
    size: u64,
) -> Option<(&'static str, String)> {
    if !is_previewable(path) {
        return None;
    }
    let uri = canonical_uri(path).ok()?;
    let version = SourceVersion {
        modified_secs: modified_ms.div_euclid(1000),
        size,
    };
    for tier in [
        ThumbnailTier::Large,
        ThumbnailTier::XLarge,
        ThumbnailTier::Normal,
        ThumbnailTier::XXLarge,
    ] {
        let candidate = tier_path(root, tier, &uri);
        if read_valid_thumbnail_header(&candidate, &uri, version).is_ok() {
            return Some((
                tier.directory_name(),
                preview_url_identity(&candidate, &version.identity(), tier.directory_name()),
            ));
        }
    }
    None
}

pub fn is_previewable(path: &Path) -> bool {
    file_media_type(path).is_some()
}

pub fn is_svg(path: &Path) -> bool {
    path.extension()
        .and_then(|value| value.to_str())
        .map(|value| value.eq_ignore_ascii_case("svg"))
        .unwrap_or(false)
}

fn is_remote_path(path: &Path) -> bool {
    let value = path.to_string_lossy();
    value.contains("://") && !value.starts_with("file://")
}

fn mime_for_path(path: &Path) -> Option<&'static str> {
    match path.extension()?.to_str()?.to_ascii_lowercase().as_str() {
        "jpg" | "jpeg" => Some("image/jpeg"),
        "png" => Some("image/png"),
        "gif" => Some("image/gif"),
        "bmp" => Some("image/bmp"),
        "webp" => Some("image/webp"),
        "svg" => Some("image/svg+xml"),
        "avif" => Some("image/avif"),
        "heic" | "heif" => Some("image/heif"),
        "tiff" | "tif" => Some("image/tiff"),
        "pdf" => Some("application/pdf"),
        "mp4" => Some("video/mp4"),
        "mkv" => Some("video/x-matroska"),
        "avi" => Some("video/x-msvideo"),
        "mov" => Some("video/quicktime"),
        "webm" => Some("video/webm"),
        "exe" => Some("application/x-ms-dos-executable"),
        "appimage" => Some("application/vnd.appimage"),
        _ => None,
    }
}

fn file_media_type(path: &Path) -> Option<&'static str> {
    match path.extension()?.to_str()?.to_ascii_lowercase().as_str() {
        "jpg" | "jpeg" | "png" | "gif" | "bmp" | "webp" | "svg" | "avif" | "heic" | "heif"
        | "tiff" | "tif" | "tga" | "ico" | "psd" | "jxl" | "exr" | "dds" | "ppm" | "pbm"
        | "pgm" => Some("image"),
        "pdf" => Some("pdf"),
        "mp4" | "mkv" | "avi" | "mov" | "webm" | "flv" | "wmv" | "m4v" | "ts" | "3gp" | "ogv"
        | "rm" | "rmvb" | "vob" | "divx" | "f4v" | "m2ts" | "mts" | "mpg" | "mpeg" | "asf"
        | "m2v" | "h264" | "h265" | "hevc" => Some("video"),
        "exe" | "appimage" => Some("app-icon"),
        _ => None,
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::thumbnail_cache::{
        cache_filename, failure_application_dir, failure_tier_path, read_valid_thumbnail,
    };
    use std::fs;
    #[cfg(unix)]
    use std::os::unix::fs::PermissionsExt;
    use std::sync::{Arc, Barrier, Mutex};

    struct CountingGenerator {
        calls: Arc<Mutex<Vec<String>>>,
        targets: Arc<Mutex<Vec<u32>>>,
    }

    impl ThumbnailGenerator for CountingGenerator {
        fn generate(&self, input: &Path, output: &Path, _target: u32) -> Result<(), String> {
            self.calls
                .lock()
                .unwrap()
                .push(input.to_string_lossy().into_owned());
            self.targets.lock().unwrap().push(_target);
            let file = std::fs::File::create(output).map_err(|error| error.to_string())?;
            let mut encoder = png::Encoder::new(std::io::BufWriter::new(file), 1, 1);
            encoder.set_color(png::ColorType::Rgba);
            encoder.set_depth(png::BitDepth::Eight);
            let mut writer = encoder.write_header().map_err(|error| error.to_string())?;
            writer
                .write_image_data(&[255, 0, 0, 255])
                .map_err(|error| error.to_string())
        }
    }

    struct ConditionalGenerator {
        calls: Arc<Mutex<Vec<String>>>,
    }

    #[cfg(unix)]
    struct PermissionCheckingGenerator {
        staging_mode: Arc<Mutex<Option<u32>>>,
    }

    #[cfg(unix)]
    impl ThumbnailGenerator for PermissionCheckingGenerator {
        fn generate(&self, _input: &Path, output: &Path, _target: u32) -> Result<(), String> {
            use std::os::unix::fs::PermissionsExt;

            let mode = fs::metadata(output)
                .map_err(|error| error.to_string())?
                .permissions()
                .mode()
                & 0o777;
            *self.staging_mode.lock().unwrap() = Some(mode);
            let file = File::create(output).map_err(|error| error.to_string())?;
            let mut encoder = png::Encoder::new(std::io::BufWriter::new(file), 1, 1);
            encoder.set_color(png::ColorType::Rgba);
            encoder.set_depth(png::BitDepth::Eight);
            let mut writer = encoder.write_header().map_err(|error| error.to_string())?;
            writer
                .write_image_data(&[255, 0, 0, 255])
                .map_err(|error| error.to_string())
        }
    }

    #[cfg(unix)]
    struct CachePermissionCheckingGenerator {
        cache: PathBuf,
        tier: ThumbnailTier,
        modes: Arc<Mutex<Option<(u32, u32, u32)>>>,
    }

    #[cfg(unix)]
    impl ThumbnailGenerator for CachePermissionCheckingGenerator {
        fn generate(&self, _input: &Path, output: &Path, _target: u32) -> Result<(), String> {
            use std::os::unix::fs::PermissionsExt;

            let root_mode = fs::metadata(&self.cache)
                .map_err(|error| error.to_string())?
                .permissions()
                .mode()
                & 0o777;
            let tier_mode = fs::metadata(self.cache.join(self.tier.directory_name()))
                .map_err(|error| error.to_string())?
                .permissions()
                .mode()
                & 0o777;
            let staging_mode = fs::metadata(output)
                .map_err(|error| error.to_string())?
                .permissions()
                .mode()
                & 0o777;
            *self.modes.lock().unwrap() = Some((root_mode, tier_mode, staging_mode));

            let file = File::create(output).map_err(|error| error.to_string())?;
            let mut encoder = png::Encoder::new(std::io::BufWriter::new(file), 1, 1);
            encoder.set_color(png::ColorType::Rgba);
            encoder.set_depth(png::BitDepth::Eight);
            let mut writer = encoder.write_header().map_err(|error| error.to_string())?;
            writer
                .write_image_data(&[255, 0, 0, 255])
                .map_err(|error| error.to_string())
        }
    }

    impl ThumbnailGenerator for ConditionalGenerator {
        fn generate(&self, input: &Path, output: &Path, target: u32) -> Result<(), String> {
            self.calls
                .lock()
                .unwrap()
                .push(input.to_string_lossy().into_owned());
            if input.file_stem().and_then(|value| value.to_str()) == Some("broken") {
                return Err("deterministic generator failure".to_string());
            }
            let file = std::fs::File::create(output).map_err(|error| error.to_string())?;
            let mut encoder = png::Encoder::new(std::io::BufWriter::new(file), target, target);
            encoder.set_color(png::ColorType::Rgba);
            encoder.set_depth(png::BitDepth::Eight);
            let mut writer = encoder.write_header().map_err(|error| error.to_string())?;
            let pixel_count = target as usize * target as usize;
            let pixels = vec![255; pixel_count * 4];
            writer
                .write_image_data(&pixels)
                .map_err(|error| error.to_string())
        }
    }

    struct ConcurrentFailureGenerator {
        barrier: Arc<Barrier>,
        calls: Arc<Mutex<Vec<String>>>,
    }

    impl ThumbnailGenerator for ConcurrentFailureGenerator {
        fn generate(&self, input: &Path, _output: &Path, _target: u32) -> Result<(), String> {
            self.calls
                .lock()
                .unwrap()
                .push(input.to_string_lossy().into_owned());
            self.barrier.wait();
            Err("deterministic concurrent generator failure".to_string())
        }
    }

    #[test]
    fn batch_uses_exact_paths_in_input_order_and_deduplicates() {
        let root = std::env::temp_dir().join(format!(
            "astrea-thumbnail-batch-order-{}",
            std::process::id()
        ));
        let cache = root.join("cache");
        fs::create_dir_all(&root).unwrap();
        let first = root.join("first.jpg");
        let second = root.join("second.mp4");
        fs::write(&first, b"first").unwrap();
        fs::write(&second, b"second").unwrap();
        let calls = Arc::new(Mutex::new(Vec::new()));
        let targets = Arc::new(Mutex::new(Vec::new()));
        let generator = CountingGenerator {
            calls: calls.clone(),
            targets,
        };
        let result = run_batch_with_generator_at(
            &[
                "256".to_string(),
                second.to_string_lossy().into_owned(),
                first.to_string_lossy().into_owned(),
                second.to_string_lossy().into_owned(),
            ],
            &generator,
            Some(&cache),
            std::time::SystemTime::now() + std::time::Duration::from_secs(4),
        )
        .unwrap();
        let items = serde_json::from_str::<serde_json::Value>(&result)
            .unwrap()
            .get("items")
            .and_then(serde_json::Value::as_array)
            .unwrap()
            .clone();

        assert_eq!(items.len(), 2);
        assert_eq!(items[0]["filePath"], second.to_string_lossy().as_ref());
        assert_eq!(items[1]["filePath"], first.to_string_lossy().as_ref());
        assert_eq!(calls.lock().unwrap().len(), 2);
        let _ = fs::remove_dir_all(root);
    }

    #[test]
    fn batch_rejects_more_than_32_paths_before_generation() {
        let root = std::env::temp_dir().join(format!(
            "astrea-thumbnail-batch-limit-{}",
            std::process::id()
        ));
        fs::create_dir_all(&root).unwrap();
        let mut args = vec!["256".to_string()];
        for index in 0..33 {
            let path = root.join(format!("file-{index}.jpg"));
            fs::write(&path, b"fixture").unwrap();
            args.push(path.to_string_lossy().into_owned());
        }
        let calls = Arc::new(Mutex::new(Vec::new()));
        let targets = Arc::new(Mutex::new(Vec::new()));
        let generator = CountingGenerator {
            calls: calls.clone(),
            targets,
        };

        let error = run_batch_with_generator_at(
            &args,
            &generator,
            Some(&root.join("cache")),
            std::time::SystemTime::now() + std::time::Duration::from_secs(4),
        )
        .unwrap_err();
        assert!(error.contains("32"));
        assert!(calls.lock().unwrap().is_empty());
        let _ = fs::remove_dir_all(root);
    }

    #[test]
    fn valid_shared_cache_hit_skips_generation_and_reuses_tier() {
        let root =
            std::env::temp_dir().join(format!("astrea-thumbnail-cache-hit-{}", std::process::id()));
        let cache = root.join("cache");
        fs::create_dir_all(&root).unwrap();
        let source = root.join("photo.png");
        write_fixture_png(&source);
        let metadata = fs::metadata(&source).unwrap();
        let version = SourceVersion::from_metadata(&metadata);
        let uri = canonical_uri(&source).unwrap();
        let cached = tier_path(&cache, ThumbnailTier::Large, &uri);
        write_standard_thumbnail(&source, &cached, &uri, version, Some("image/png")).unwrap();

        let calls = Arc::new(Mutex::new(Vec::new()));
        let generator = CountingGenerator {
            calls: calls.clone(),
            targets: Arc::new(Mutex::new(Vec::new())),
        };
        let result = run_batch_with_generator_at(
            &["200".to_string(), source.to_string_lossy().into_owned()],
            &generator,
            Some(&cache),
            SystemTime::now() + Duration::from_secs(4),
        )
        .unwrap();
        let item = serde_json::from_str::<serde_json::Value>(&result).unwrap()["items"][0].clone();

        assert_eq!(item["status"], "ready");
        assert_eq!(item["cacheTier"], "large");
        assert!(item["previewUrl"].as_str().unwrap().contains("/large/"));
        assert!(calls.lock().unwrap().is_empty());
        let _ = fs::remove_dir_all(root);
    }

    #[test]
    fn requested_target_selects_standard_tier_generation_size() {
        let root =
            std::env::temp_dir().join(format!("astrea-thumbnail-tier-{}", std::process::id()));
        fs::create_dir_all(&root).unwrap();
        let source = root.join("clip.mp4");
        fs::write(&source, b"video").unwrap();
        let targets = Arc::new(Mutex::new(Vec::new()));
        let generator = CountingGenerator {
            calls: Arc::new(Mutex::new(Vec::new())),
            targets: targets.clone(),
        };

        let result = run_batch_with_generator_at(
            &["640".to_string(), source.to_string_lossy().into_owned()],
            &generator,
            Some(&root.join("cache")),
            SystemTime::now() + Duration::from_secs(4),
        )
        .unwrap();
        let item = serde_json::from_str::<serde_json::Value>(&result).unwrap()["items"][0].clone();

        assert_eq!(item["status"], "ready");
        assert_eq!(item["cacheTier"], "xx-large");
        assert_eq!(targets.lock().unwrap().as_slice(), &[1024]);
        let _ = fs::remove_dir_all(root);
    }

    #[test]
    fn recent_file_is_deferred_without_starting_generator() {
        let root =
            std::env::temp_dir().join(format!("astrea-thumbnail-recent-{}", std::process::id()));
        fs::create_dir_all(&root).unwrap();
        let source = root.join("photo.png");
        fs::write(&source, b"still changing").unwrap();
        let calls = Arc::new(Mutex::new(Vec::new()));
        let generator = CountingGenerator {
            calls: calls.clone(),
            targets: Arc::new(Mutex::new(Vec::new())),
        };

        let result = run_batch_with_generator_at(
            &["128".to_string(), source.to_string_lossy().into_owned()],
            &generator,
            Some(&root.join("cache")),
            SystemTime::now(),
        )
        .unwrap();
        let item = serde_json::from_str::<serde_json::Value>(&result).unwrap()["items"][0].clone();

        assert_eq!(item["status"], "deferred");
        assert_eq!(item["retryable"], true);
        assert!(item["retryAfterMs"].as_u64().unwrap() > 0);
        assert_eq!(item["reason"], "recently-modified");
        assert!(calls.lock().unwrap().is_empty());
        let _ = fs::remove_dir_all(root);
    }

    #[cfg(unix)]
    #[test]
    fn cache_paths_are_private_before_generator_runs() {
        use std::os::unix::fs::PermissionsExt;

        let root = std::env::temp_dir().join(format!(
            "astrea-thumbnail-private-generation-{}",
            std::process::id()
        ));
        let cache = root.join("cache");
        fs::create_dir_all(&root).unwrap();
        let source = root.join("photo.png");
        write_fixture_png(&source);
        let staging_mode = Arc::new(Mutex::new(None));
        let generator = PermissionCheckingGenerator {
            staging_mode: staging_mode.clone(),
        };

        let result = run_batch_with_generator_at(
            &["128".to_string(), source.to_string_lossy().into_owned()],
            &generator,
            Some(&cache),
            SystemTime::now() + Duration::from_secs(4),
        )
        .unwrap();
        let item = serde_json::from_str::<serde_json::Value>(&result).unwrap()["items"][0].clone();
        assert_eq!(item["status"], "ready");
        assert_eq!(
            fs::metadata(&cache).unwrap().permissions().mode() & 0o777,
            0o700
        );
        assert_eq!(
            fs::metadata(cache.join("normal"))
                .unwrap()
                .permissions()
                .mode()
                & 0o777,
            0o700
        );
        assert_eq!(*staging_mode.lock().unwrap(), Some(0o600));
        let uri = canonical_uri(&source).unwrap();
        let output = tier_path(&cache, ThumbnailTier::Normal, &uri);
        assert_eq!(
            fs::metadata(output).unwrap().permissions().mode() & 0o777,
            0o600
        );

        let _ = fs::remove_dir_all(root);
    }

    #[cfg(unix)]
    #[test]
    fn pre_existing_thumbnail_root_is_private_before_success_generation() {
        use std::os::unix::fs::PermissionsExt;

        let root = std::env::temp_dir().join(format!(
            "astrea-thumbnail-existing-root-permissions-{}",
            std::process::id()
        ));
        let cache = root.join("cache");
        fs::create_dir_all(&cache).unwrap();
        fs::set_permissions(&cache, fs::Permissions::from_mode(0o755)).unwrap();
        let source = root.join("photo.png");
        write_fixture_png(&source);
        let modes = Arc::new(Mutex::new(None));
        let generator = CachePermissionCheckingGenerator {
            cache: cache.clone(),
            tier: ThumbnailTier::Normal,
            modes: modes.clone(),
        };

        let result = run_batch_with_generator_at(
            &["128".to_string(), source.to_string_lossy().into_owned()],
            &generator,
            Some(&cache),
            SystemTime::now() + Duration::from_secs(4),
        )
        .unwrap();
        let item = serde_json::from_str::<serde_json::Value>(&result).unwrap()["items"][0].clone();
        assert_eq!(item["status"], "ready");
        assert_eq!(*modes.lock().unwrap(), Some((0o700, 0o700, 0o600)));
        assert_eq!(
            fs::metadata(&cache).unwrap().permissions().mode() & 0o777,
            0o700
        );
        assert_eq!(
            fs::metadata(cache.join("normal"))
                .unwrap()
                .permissions()
                .mode()
                & 0o777,
            0o700
        );

        let _ = fs::remove_dir_all(root);
    }

    #[cfg(unix)]
    #[test]
    fn pre_existing_failure_directories_are_private_before_failure_install() {
        use std::os::unix::fs::PermissionsExt;

        let root = std::env::temp_dir().join(format!(
            "astrea-thumbnail-existing-failure-permissions-{}",
            std::process::id()
        ));
        let cache = root.join("cache");
        let fail = cache.join("fail");
        fs::create_dir_all(&fail).unwrap();
        fs::set_permissions(&cache, fs::Permissions::from_mode(0o755)).unwrap();
        fs::set_permissions(&fail, fs::Permissions::from_mode(0o755)).unwrap();
        let source = root.join("broken.mp4");
        fs::write(&source, b"broken").unwrap();
        let generator = ConditionalGenerator {
            calls: Arc::new(Mutex::new(Vec::new())),
        };

        let result = run_batch_with_generator_at(
            &["128".to_string(), source.to_string_lossy().into_owned()],
            &generator,
            Some(&cache),
            SystemTime::now() + Duration::from_secs(4),
        )
        .unwrap();
        let item = serde_json::from_str::<serde_json::Value>(&result).unwrap()["items"][0].clone();
        assert_eq!(item["status"], "failed");
        let application_dir = failure_application_dir(&cache);
        assert_eq!(
            fs::metadata(&cache).unwrap().permissions().mode() & 0o777,
            0o700
        );
        assert_eq!(
            fs::metadata(&fail).unwrap().permissions().mode() & 0o777,
            0o700
        );
        assert_eq!(
            fs::metadata(&application_dir).unwrap().permissions().mode() & 0o777,
            0o700
        );
        let uri = canonical_uri(&source).unwrap();
        let failure = failure_tier_path(&cache, &uri);
        assert_eq!(
            fs::metadata(failure).unwrap().permissions().mode() & 0o777,
            0o600
        );

        let _ = fs::remove_dir_all(root);
    }

    #[test]
    fn failure_entries_suppress_same_source_and_retry_after_size_change() {
        let root =
            std::env::temp_dir().join(format!("astrea-thumbnail-failure-{}", std::process::id()));
        let cache = root.join("cache");
        fs::create_dir_all(&root).unwrap();
        let healthy = root.join("healthy.png");
        let broken = root.join("broken.mp4");
        write_fixture_png(&healthy);
        fs::write(&broken, b"broken").unwrap();
        let first_calls = Arc::new(Mutex::new(Vec::new()));
        let first_generator = ConditionalGenerator {
            calls: first_calls.clone(),
        };

        let result = run_batch_with_generator_at(
            &[
                "128".to_string(),
                healthy.to_string_lossy().into_owned(),
                broken.to_string_lossy().into_owned(),
            ],
            &first_generator,
            Some(&cache),
            SystemTime::now() + Duration::from_secs(4),
        )
        .unwrap();
        let items = serde_json::from_str::<serde_json::Value>(&result).unwrap()["items"]
            .as_array()
            .unwrap()
            .clone();
        assert_eq!(items[0]["status"], "ready");
        assert_eq!(items[1]["status"], "failed");
        assert_eq!(first_calls.lock().unwrap().len(), 2);
        let failure_uri = canonical_uri(&broken).unwrap();
        let failure_path = cache
            .join("fail")
            .join(format!("orbit-explorer-{}", env!("CARGO_PKG_VERSION")))
            .join(cache_filename(&failure_uri));
        assert!(failure_path.is_file());
        assert_eq!(
            fs::metadata(failure_path.parent().unwrap())
                .unwrap()
                .permissions()
                .mode()
                & 0o777,
            0o700
        );
        assert_eq!(
            fs::metadata(&failure_path).unwrap().permissions().mode() & 0o777,
            0o600
        );

        let second_calls = Arc::new(Mutex::new(Vec::new()));
        let second_generator = ConditionalGenerator {
            calls: second_calls.clone(),
        };
        let suppressed = run_batch_with_generator_at(
            &[
                "128".to_string(),
                healthy.to_string_lossy().into_owned(),
                broken.to_string_lossy().into_owned(),
            ],
            &second_generator,
            Some(&cache),
            SystemTime::now() + Duration::from_secs(4),
        )
        .unwrap();
        let suppressed_items =
            serde_json::from_str::<serde_json::Value>(&suppressed).unwrap()["items"]
                .as_array()
                .unwrap()
                .clone();
        assert_eq!(suppressed_items[1]["status"], "failed");
        assert!(second_calls.lock().unwrap().is_empty());

        fs::write(&broken, b"broken source changed").unwrap();
        let third_calls = Arc::new(Mutex::new(Vec::new()));
        let third_generator = ConditionalGenerator {
            calls: third_calls.clone(),
        };
        let retried = run_batch_with_generator_at(
            &["128".to_string(), broken.to_string_lossy().into_owned()],
            &third_generator,
            Some(&cache),
            SystemTime::now() + Duration::from_secs(4),
        )
        .unwrap();
        let retried_item =
            serde_json::from_str::<serde_json::Value>(&retried).unwrap()["items"][0].clone();
        assert_eq!(retried_item["status"], "failed");
        assert_eq!(
            third_calls.lock().unwrap().as_slice(),
            &[broken.to_string_lossy().as_ref()]
        );
        let _ = fs::remove_dir_all(root);
    }

    #[test]
    fn concurrent_failures_install_independent_source_scoped_entries() {
        let root = std::env::temp_dir().join(format!(
            "astrea-thumbnail-concurrent-failures-{}",
            std::process::id()
        ));
        let cache = root.join("cache");
        fs::create_dir_all(&root).unwrap();
        let sources = (0..4)
            .map(|index| {
                let source = root.join(format!("failed-{index}.mp4"));
                fs::write(&source, format!("source-{index}")).unwrap();
                source
            })
            .collect::<Vec<_>>();
        let calls = Arc::new(Mutex::new(Vec::new()));
        let generator = ConcurrentFailureGenerator {
            barrier: Arc::new(Barrier::new(sources.len())),
            calls: calls.clone(),
        };

        let args = std::iter::once("128".to_string())
            .chain(
                sources
                    .iter()
                    .map(|path| path.to_string_lossy().into_owned()),
            )
            .collect::<Vec<_>>();
        let result = run_batch_with_generator_at(
            &args,
            &generator,
            Some(&cache),
            SystemTime::now() + Duration::from_secs(4),
        )
        .unwrap();
        let items = serde_json::from_str::<serde_json::Value>(&result).unwrap()["items"]
            .as_array()
            .unwrap()
            .clone();

        assert_eq!(items.len(), sources.len());
        assert!(items.iter().all(|item| item["status"] == "failed"));
        assert_eq!(calls.lock().unwrap().len(), sources.len());
        for (index, source) in sources.iter().enumerate() {
            let uri = canonical_uri(source).unwrap();
            let version = SourceVersion::from_metadata(&fs::metadata(source).unwrap());
            let failure = failure_tier_path(&cache, &uri);
            assert!(failure.is_file(), "missing failure entry for {source:?}");
            assert!(read_failure_entry(&failure, &uri, version).is_ok());
            assert_eq!(items[index]["filePath"], source.to_string_lossy().as_ref());
            for (other_index, other_source) in sources.iter().enumerate() {
                if other_index == index {
                    continue;
                }
                let other_uri = canonical_uri(other_source).unwrap();
                assert!(read_valid_thumbnail(&failure, &other_uri, version, None).is_err());
            }
        }
        let leftovers = fs::read_dir(failure_application_dir(&cache))
            .unwrap()
            .filter_map(Result::ok)
            .filter(|entry| {
                entry
                    .file_name()
                    .to_string_lossy()
                    .starts_with(".failure-input-")
            })
            .collect::<Vec<_>>();
        assert!(leftovers.is_empty());

        let _ = fs::remove_dir_all(root);
    }

    #[test]
    fn real_ffmpeg_generator_produces_a_readable_standard_thumbnail() {
        if Command::new("ffmpeg").arg("-version").output().is_err() {
            eprintln!("SKIPPED: ffmpeg is unavailable");
            return;
        }

        let root =
            std::env::temp_dir().join(format!("astrea-thumbnail-ffmpeg-{}", std::process::id()));
        let cache = root.join("cache");
        fs::create_dir_all(&root).unwrap();
        let source = root.join("fixture.mp4");
        let fixture = Command::new("ffmpeg")
            .args([
                "-v",
                "error",
                "-f",
                "lavfi",
                "-i",
                "color=c=red:s=16x16:d=2",
                "-frames:v",
                "2",
                "-c:v",
                "mpeg4",
            ])
            .arg(&source)
            .status()
            .unwrap();
        assert!(fixture.success());

        let result = run_batch_with_generator_at(
            &["128".to_string(), source.to_string_lossy().into_owned()],
            &ProcessThumbnailGenerator,
            Some(&cache),
            SystemTime::now() + Duration::from_secs(4),
        )
        .unwrap();
        let item = serde_json::from_str::<serde_json::Value>(&result).unwrap()["items"][0].clone();
        assert_eq!(item["status"], "ready");

        let uri = canonical_uri(&source).unwrap();
        let output = tier_path(&cache, ThumbnailTier::Normal, &uri);
        let file = std::fs::File::open(&output).unwrap();
        let mut reader = png::Decoder::new(std::io::BufReader::new(file))
            .read_info()
            .unwrap();
        let mut buffer = vec![0; reader.output_buffer_size().unwrap()];
        reader.next_frame(&mut buffer).unwrap();
        let version = SourceVersion::from_metadata(&fs::metadata(&source).unwrap());
        assert!(read_valid_thumbnail(&output, &uri, version, Some("video/mp4")).is_ok());
        let _ = fs::remove_dir_all(root);
    }

    #[cfg(unix)]
    #[test]
    fn unreadable_source_does_not_spawn_or_persist_failure() {
        use std::os::unix::fs::PermissionsExt;

        let root = std::env::temp_dir().join(format!(
            "astrea-thumbnail-unreadable-{}",
            std::process::id()
        ));
        let cache = root.join("cache");
        fs::create_dir_all(&root).unwrap();
        let source = root.join("secret.png");
        write_fixture_png(&source);
        fs::set_permissions(&source, fs::Permissions::from_mode(0o000)).unwrap();
        if std::fs::File::open(&source).is_ok() {
            eprintln!("SKIPPED: test user can read mode-000 files");
            fs::set_permissions(&source, fs::Permissions::from_mode(0o600)).unwrap();
            let _ = fs::remove_dir_all(root);
            return;
        }

        let calls = Arc::new(Mutex::new(Vec::new()));
        let generator = CountingGenerator {
            calls: calls.clone(),
            targets: Arc::new(Mutex::new(Vec::new())),
        };
        let result = run_batch_with_generator_at(
            &["128".to_string(), source.to_string_lossy().into_owned()],
            &generator,
            Some(&cache),
            SystemTime::now() + Duration::from_secs(4),
        )
        .unwrap();
        let item = serde_json::from_str::<serde_json::Value>(&result).unwrap()["items"][0].clone();
        assert_eq!(item["status"], "unavailable");
        assert_eq!(item["retryable"], false);
        assert_eq!(item["reason"], "unreadable");
        assert!(calls.lock().unwrap().is_empty());
        assert!(!cache.exists());
        assert!(!cache.join("fail").exists());
        fs::set_permissions(&source, fs::Permissions::from_mode(0o600)).unwrap();
        let _ = fs::remove_dir_all(root);
    }

    #[test]
    fn corrupt_cached_png_is_replaced_when_source_is_generatable() {
        let root = std::env::temp_dir().join(format!(
            "astrea-thumbnail-corrupt-cache-{}",
            std::process::id()
        ));
        let cache = root.join("cache");
        fs::create_dir_all(&root).unwrap();
        let source = root.join("photo.png");
        write_fixture_png(&source);
        let metadata = fs::metadata(&source).unwrap();
        let version = SourceVersion::from_metadata(&metadata);
        let uri = canonical_uri(&source).unwrap();
        let cached = tier_path(&cache, ThumbnailTier::Normal, &uri);
        write_standard_thumbnail(&source, &cached, &uri, version, Some("image/png")).unwrap();
        let mut bytes = fs::read(&cached).unwrap();
        let idat = bytes.windows(4).position(|chunk| chunk == b"IDAT").unwrap();
        let data_length = u32::from_be_bytes(bytes[idat - 4..idat].try_into().unwrap()) as usize;
        bytes.truncate(idat + 4 + data_length / 2);
        fs::write(&cached, bytes).unwrap();

        let calls = Arc::new(Mutex::new(Vec::new()));
        let generator = CountingGenerator {
            calls: calls.clone(),
            targets: Arc::new(Mutex::new(Vec::new())),
        };
        let result = run_batch_with_generator_at(
            &["128".to_string(), source.to_string_lossy().into_owned()],
            &generator,
            Some(&cache),
            SystemTime::now() + Duration::from_secs(4),
        )
        .unwrap();
        let item = serde_json::from_str::<serde_json::Value>(&result).unwrap()["items"][0].clone();
        assert_eq!(item["status"], "ready");
        assert_eq!(
            calls.lock().unwrap().as_slice(),
            &[source.to_string_lossy().as_ref()]
        );
        assert!(read_valid_thumbnail(&cached, &uri, version, Some("image/png")).is_ok());
        let _ = fs::remove_dir_all(root);
    }

    #[test]
    fn never_generates_for_sources_inside_the_global_thumbnail_tree() {
        let subtrees = [
            ("normal", "source.png"),
            ("large", "source.png"),
            ("x-large", "source.png"),
            ("xx-large", "source.png"),
            ("fail", "source.png"),
            ("fail/orbit-explorer-test", "source.png"),
            ("normal", ".orbit-thumbnail.tmp.png"),
        ];
        for (index, (subtree, file_name)) in subtrees.iter().enumerate() {
            let root = std::env::temp_dir().join(format!(
                "astrea-thumbnail-self-cache-{index}-{}",
                std::process::id()
            ));
            let cache = root.join("thumbnails");
            let source = cache.join(subtree).join(file_name);
            fs::create_dir_all(source.parent().unwrap()).unwrap();
            write_fixture_png(&source);
            let calls = Arc::new(Mutex::new(Vec::new()));
            let generator = CountingGenerator {
                calls: calls.clone(),
                targets: Arc::new(Mutex::new(Vec::new())),
            };

            let result = run_batch_with_generator_at(
                &["128".to_string(), source.to_string_lossy().into_owned()],
                &generator,
                Some(&cache),
                SystemTime::now() + Duration::from_secs(4),
            )
            .unwrap();
            let item =
                serde_json::from_str::<serde_json::Value>(&result).unwrap()["items"][0].clone();
            assert_eq!(item["status"], "direct", "subtree {subtree}");
            assert!(item["previewUrl"].as_str().unwrap().starts_with("file:"));
            assert!(calls.lock().unwrap().is_empty(), "subtree {subtree}");
            let uri = canonical_uri(&source).unwrap();
            assert!(!tier_path(&cache, ThumbnailTier::Normal, &uri).exists());
            assert!(!failure_tier_path(&cache, &uri).exists());
            let _ = fs::remove_dir_all(root);
        }
    }

    #[cfg(unix)]
    #[test]
    fn self_cache_containment_protects_lexical_and_physical_symlink_aliases() {
        let root = std::env::temp_dir().join(format!(
            "astrea-thumbnail-self-cache-aliases-{}",
            std::process::id()
        ));
        let cache = root.join("thumbnails");
        let outside = root.join("outside");
        fs::create_dir_all(cache.join("normal")).unwrap();
        fs::create_dir_all(&outside).unwrap();

        let outside_source = outside.join("outside.png");
        write_fixture_png(&outside_source);
        let inside_symlink = cache.join("normal").join("inside-link.png");
        std::os::unix::fs::symlink(&outside_source, &inside_symlink).unwrap();

        let real_cache_source = cache.join("normal").join("real-cache.png");
        write_fixture_png(&real_cache_source);
        let outside_symlink = outside.join("outside-link.png");
        std::os::unix::fs::symlink(&real_cache_source, &outside_symlink).unwrap();

        let lexical_dotdot = cache
            .join("normal")
            .join("..")
            .join("normal")
            .join("dotdot.png");
        write_fixture_png(&lexical_dotdot);

        let calls = Arc::new(Mutex::new(Vec::new()));
        let generator = CountingGenerator {
            calls: calls.clone(),
            targets: Arc::new(Mutex::new(Vec::new())),
        };
        for path in [&inside_symlink, &outside_symlink, &lexical_dotdot] {
            let result = run_batch_with_generator_at(
                &["128".to_string(), path.to_string_lossy().into_owned()],
                &generator,
                Some(&cache),
                SystemTime::now() + Duration::from_secs(4),
            )
            .unwrap();
            let item =
                serde_json::from_str::<serde_json::Value>(&result).unwrap()["items"][0].clone();
            assert_eq!(item["status"], "direct", "path {path:?}");
            assert!(
                item["previewUrl"]
                    .as_str()
                    .unwrap()
                    .contains("?sourceVersion=")
            );
            let uri = canonical_uri(path).unwrap();
            assert!(!failure_tier_path(&cache, &uri).exists());
        }
        assert!(calls.lock().unwrap().is_empty());

        let _ = fs::remove_dir_all(root);
    }

    #[test]
    fn sibling_thumbnail_backup_directory_is_not_the_global_cache() {
        let root = std::env::temp_dir().join(format!(
            "astrea-thumbnail-cache-sibling-{}",
            std::process::id()
        ));
        let cache = root.join("thumbnails");
        let source = root.join("thumbnails-backup").join("source.png");
        fs::create_dir_all(source.parent().unwrap()).unwrap();
        write_fixture_png(&source);
        let calls = Arc::new(Mutex::new(Vec::new()));
        let generator = CountingGenerator {
            calls: calls.clone(),
            targets: Arc::new(Mutex::new(Vec::new())),
        };

        let result = run_batch_with_generator_at(
            &["128".to_string(), source.to_string_lossy().into_owned()],
            &generator,
            Some(&cache),
            SystemTime::now() + Duration::from_secs(4),
        )
        .unwrap();
        let item = serde_json::from_str::<serde_json::Value>(&result).unwrap()["items"][0].clone();
        assert_eq!(item["status"], "ready");
        assert_eq!(calls.lock().unwrap().len(), 1);
        let _ = fs::remove_dir_all(root);
    }

    #[test]
    fn unsupported_item_isolated_from_other_batch_results() {
        let root = std::env::temp_dir().join(format!(
            "astrea-thumbnail-item-status-{}",
            std::process::id()
        ));
        fs::create_dir_all(&root).unwrap();
        let supported = root.join("photo.png");
        let unsupported = root.join("notes.txt");
        write_fixture_png(&supported);
        fs::write(&unsupported, b"notes").unwrap();
        let generator = CountingGenerator {
            calls: Arc::new(Mutex::new(Vec::new())),
            targets: Arc::new(Mutex::new(Vec::new())),
        };

        let result = run_batch_with_generator_at(
            &[
                "128".to_string(),
                supported.to_string_lossy().into_owned(),
                unsupported.to_string_lossy().into_owned(),
            ],
            &generator,
            Some(&root.join("cache")),
            SystemTime::now() + Duration::from_secs(4),
        )
        .unwrap();
        let items = serde_json::from_str::<serde_json::Value>(&result).unwrap()["items"]
            .as_array()
            .unwrap()
            .clone();

        assert_eq!(items[0]["status"], "ready");
        assert_eq!(items[1]["status"], "unsupported");
        let _ = fs::remove_dir_all(root);
    }

    #[test]
    fn direct_preview_url_identity_changes_with_source_version() {
        let root = std::env::temp_dir().join(format!(
            "astrea-direct-preview-identity-{}",
            std::process::id()
        ));
        fs::create_dir_all(&root).unwrap();
        let source = root.join("source.png");
        write_fixture_png(&source);
        let first = preview_url(&source, false, 1_000, 11);
        let second = preview_url(&source, false, 2_000, 12);
        let file_url = json::file_url(&source);

        assert_ne!(first, second);
        assert!(first.starts_with(&format!("{file_url}?sourceVersion=")));
        assert!(first.contains("cacheTier=direct"));
        assert_eq!(first.split('?').next(), Some(file_url.as_str()));
        assert!(second.contains("sourceVersion=2%3A12"));

        let _ = fs::remove_dir_all(root);
    }

    fn write_fixture_png(path: &Path) {
        let file = std::fs::File::create(path).unwrap();
        let mut encoder = png::Encoder::new(std::io::BufWriter::new(file), 1, 1);
        encoder.set_color(png::ColorType::Rgba);
        encoder.set_depth(png::BitDepth::Eight);
        let mut writer = encoder.write_header().unwrap();
        writer.write_image_data(&[255, 0, 0, 255]).unwrap();
    }

    #[test]
    fn preview_url_percent_encodes_local_image_paths() {
        let root =
            std::env::temp_dir().join(format!("astrea-preview-url-test-{}", std::process::id()));
        let _ = fs::remove_dir_all(&root);
        fs::create_dir_all(&root).unwrap();
        let path = root.join("img # one.png");
        fs::write(&path, "x").unwrap();

        let url = json::file_url(&path);

        assert!(url.ends_with("img%20%23%20one.png"));
        assert!(!url.ends_with("img # one.png"));
        let _ = fs::remove_dir_all(root);
    }
}

#[cfg(test)]
mod listing_preview_tests {
    use super::*;
    use std::fs;
    use std::time::{Duration, UNIX_EPOCH};

    fn fixture_png(path: &Path) {
        let file = fs::File::create(path).unwrap();
        let mut encoder = png::Encoder::new(std::io::BufWriter::new(file), 1, 1);
        encoder.set_color(png::ColorType::Rgba);
        encoder.set_depth(png::BitDepth::Eight);
        let mut writer = encoder.write_header().unwrap();
        writer.write_image_data(&[255, 0, 0, 255]).unwrap();
    }

    fn millis(path: &Path) -> (i64, u64) {
        let metadata = fs::metadata(path).unwrap();
        let modified = metadata
            .modified()
            .unwrap()
            .duration_since(UNIX_EPOCH)
            .unwrap()
            .as_millis() as i64;
        (modified, metadata.len())
    }

    fn cache_thumbnail(source: &Path, cache: &Path, tier: ThumbnailTier) {
        let uri = canonical_uri(source).unwrap();
        let version = SourceVersion::from_metadata(&fs::metadata(source).unwrap());
        write_standard_thumbnail(
            source,
            &tier_path(cache, tier, &uri),
            &uri,
            version,
            Some("image/png"),
        )
        .unwrap();
    }

    fn fixture_root(name: &str) -> PathBuf {
        let root = std::env::temp_dir().join(format!(
            "astrea-listing-preview-{name}-{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&root);
        fs::create_dir_all(root.join("cache")).unwrap();
        root
    }

    fn write_two_page_pdf(path: &Path) {
        let red = "1 0 0 rg 0 0 72 72 re f";
        let blue = "0 0 1 rg 0 0 72 72 re f";
        let objects = [
            "<< /Type /Catalog /Pages 2 0 R >>".to_string(),
            "<< /Type /Pages /Kids [3 0 R 5 0 R] /Count 2 >>".to_string(),
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 72 72] /Contents 4 0 R >>".to_string(),
            format!("<< /Length {} >>\nstream\n{red}\nendstream", red.len() + 1),
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 72 72] /Contents 6 0 R >>".to_string(),
            format!(
                "<< /Length {} >>\nstream\n{blue}\nendstream",
                blue.len() + 1
            ),
        ];
        let mut pdf = b"%PDF-1.4\n".to_vec();
        let mut offsets = vec![0usize];
        for (index, object) in objects.iter().enumerate() {
            offsets.push(pdf.len());
            pdf.extend_from_slice(format!("{} 0 obj\n{}\nendobj\n", index + 1, object).as_bytes());
        }
        let xref_offset = pdf.len();
        pdf.extend_from_slice(
            format!("xref\n0 {}\n0000000000 65535 f \n", objects.len() + 1).as_bytes(),
        );
        for offset in offsets.iter().skip(1) {
            pdf.extend_from_slice(format!("{offset:010} 00000 n \n").as_bytes());
        }
        pdf.extend_from_slice(
            format!(
                "trailer\n<< /Size {} /Root 1 0 R >>\nstartxref\n{}\n%%EOF\n",
                objects.len() + 1,
                xref_offset
            )
            .as_bytes(),
        );
        fs::write(path, pdf).unwrap();
    }

    #[test]
    fn pdfs_are_previewable_but_do_not_use_direct_image_urls() {
        let path = Path::new("a file.PDF");

        assert_eq!(file_media_type(path), Some("pdf"));
        assert_eq!(mime_for_path(path), Some("application/pdf"));
        assert!(is_previewable(path));
        assert!(preview_url(path, false, 0, 0).is_empty());
    }

    #[test]
    fn real_pdf_generator_caches_only_the_first_page_for_directory_listings() {
        if Command::new("pdftoppm").arg("-v").output().is_err() {
            eprintln!("SKIPPED: pdftoppm is unavailable");
            return;
        }

        let root = fixture_root("pdf");
        let cache = root.join("cache");
        let source = root.join("two page red then blue.PDF");
        write_two_page_pdf(&source);

        let result = run_batch_with_generator_at(
            &["128".to_string(), source.to_string_lossy().into_owned()],
            &ProcessThumbnailGenerator,
            Some(&cache),
            SystemTime::now() + Duration::from_secs(4),
        )
        .unwrap();
        let item = serde_json::from_str::<serde_json::Value>(&result).unwrap()["items"][0].clone();
        assert_eq!(item["status"], "ready");

        let uri = canonical_uri(&source).unwrap();
        let output = tier_path(&cache, ThumbnailTier::Normal, &uri);
        let file = File::open(&output).unwrap();
        let mut reader = png::Decoder::new(std::io::BufReader::new(file))
            .read_info()
            .unwrap();
        let info = reader.info();
        assert!(info.width <= 128 && info.height <= 128);
        let mut pixels = vec![0; reader.output_buffer_size().unwrap()];
        let frame = reader.next_frame(&mut pixels).unwrap();
        let center = ((frame.height / 2 * frame.width + frame.width / 2) as usize)
            * frame.color_type.samples() as usize;
        assert_eq!(&pixels[center..center + 3], &[255, 0, 0]);

        let metadata = fs::metadata(&source).unwrap();
        let version = SourceVersion::from_metadata(&metadata);
        assert!(read_valid_thumbnail(&output, &uri, version, Some("application/pdf")).is_ok());
        let (modified_ms, size) = millis(&source);
        assert!(listing_cached_preview(&cache, &source, modified_ms, size).is_some());

        let _ = fs::remove_dir_all(root);
    }

    #[test]
    fn listing_reuses_xxlarge_when_no_smaller_cache_tier_exists() {
        let root = fixture_root("xxlarge");
        let cache = root.join("cache");
        let source = root.join("photo.png");
        fixture_png(&source);
        cache_thumbnail(&source, &cache, ThumbnailTier::XXLarge);
        let (modified_ms, size) = millis(&source);
        let preview = listing_cached_preview(&cache, &source, modified_ms, size);
        assert_eq!(preview.as_ref().map(|(tier, _)| *tier), Some("xx-large"));
        let _ = fs::remove_dir_all(root);
    }

    #[test]
    fn listing_returns_the_valid_cached_thumbnail_with_its_tier_identity() {
        let root = fixture_root("valid");
        let cache = root.join("cache");
        let source = root.join("photo.png");
        fixture_png(&source);
        cache_thumbnail(&source, &cache, ThumbnailTier::Large);
        let (modified_ms, size) = millis(&source);

        let (tier, url) = listing_cached_preview(&cache, &source, modified_ms, size)
            .expect("a valid large thumbnail is listed");

        assert_eq!(tier, "large");
        let uri = canonical_uri(&source).unwrap();
        let expected = tier_path(&cache, ThumbnailTier::Large, &uri);
        assert!(url.starts_with(&json::file_url(&expected)));
        assert!(url.ends_with(&format!(
            "?sourceVersion={}&cacheTier=large",
            SourceVersion::from_metadata(&fs::metadata(&source).unwrap())
                .identity()
                .replace(':', "%3A")
        )));
        let _ = fs::remove_dir_all(root);
    }

    #[test]
    fn listing_prefers_large_then_x_large_then_normal() {
        let root = fixture_root("order");
        let cache = root.join("cache");
        let source = root.join("photo.png");
        fixture_png(&source);
        let (modified_ms, size) = millis(&source);

        cache_thumbnail(&source, &cache, ThumbnailTier::Normal);
        assert_eq!(
            listing_cached_preview(&cache, &source, modified_ms, size)
                .unwrap()
                .0,
            "normal"
        );
        cache_thumbnail(&source, &cache, ThumbnailTier::XLarge);
        assert_eq!(
            listing_cached_preview(&cache, &source, modified_ms, size)
                .unwrap()
                .0,
            "x-large"
        );
        cache_thumbnail(&source, &cache, ThumbnailTier::Large);
        assert_eq!(
            listing_cached_preview(&cache, &source, modified_ms, size)
                .unwrap()
                .0,
            "large"
        );
        let _ = fs::remove_dir_all(root);
    }

    #[test]
    fn listing_falls_back_to_direct_when_the_thumbnail_is_stale() {
        let root = fixture_root("stale");
        let cache = root.join("cache");
        let source = root.join("photo.png");
        fixture_png(&source);
        cache_thumbnail(&source, &cache, ThumbnailTier::Large);

        // The original changed after its thumbnail was written: the thumbnail's mtime no longer matches.
        let changed = UNIX_EPOCH + Duration::from_secs(1_700_000_000);
        fs::File::options()
            .write(true)
            .open(&source)
            .unwrap()
            .set_modified(changed)
            .unwrap();
        let (modified_ms, size) = millis(&source);

        assert!(listing_cached_preview(&cache, &source, modified_ms, size).is_none());
        let _ = fs::remove_dir_all(root);
    }

    #[test]
    fn listing_falls_back_to_direct_when_no_thumbnail_exists() {
        let root = fixture_root("missing");
        let cache = root.join("cache");
        let source = root.join("photo.png");
        fixture_png(&source);
        let (modified_ms, size) = millis(&source);

        assert!(listing_cached_preview(&cache, &source, modified_ms, size).is_none());
        let _ = fs::remove_dir_all(root);
    }

    #[test]
    fn listing_ignores_non_image_files() {
        let root = fixture_root("text");
        let cache = root.join("cache");
        let source = root.join("notes.txt");
        fs::write(&source, b"text").unwrap();
        let (modified_ms, size) = millis(&source);

        assert!(listing_cached_preview(&cache, &source, modified_ms, size).is_none());
        let _ = fs::remove_dir_all(root);
    }
}
