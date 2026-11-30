use rayon::prelude::*;
use std::cmp::Ordering;
use std::env;
use std::fs;
#[cfg(unix)]
use std::os::unix::fs::PermissionsExt;
use std::path::{Path, PathBuf};
use std::time::UNIX_EPOCH;

use crate::json;
use crate::thumbnails;
use crate::visual_icon;

const SEARCH_MAX_DEPTH: usize = 8;
const SEARCH_MAX_RESULTS: usize = 2_000;

#[derive(Clone)]
pub struct Entry {
    pub name: String,
    pub path: String,
    pub is_dir: bool,
    pub executable: bool,
    pub is_hidden: bool,
    pub is_symlink: bool,
    pub symlink_broken: bool,
    pub size: i64,
    pub modified_ms: i64,
    pub kind: String,
    pub preview_url: String,
    pub remote: bool,
    pub metadata_limited: bool,
    pub filesystem: String,
    pub icon_names: Vec<String>,
    // "direct", a cached thumbnail tier name ("large", "x-large", "normal"), or empty without a preview.
    pub preview_tier: String,
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
enum PreviewMode {
    None,
    Direct,
}

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct ListingProfile {
    pub remote: bool,
    pub filesystem: String,
}

impl PreviewMode {
    fn parse(value: &str) -> Option<Self> {
        match value {
            "none" => Some(Self::None),
            "direct" => Some(Self::Direct),
            _ => None,
        }
    }
}

#[derive(Clone, Debug, Eq, PartialEq)]
struct MountInfoEntry {
    mount_point: PathBuf,
    fs_type: String,
}

#[derive(Clone, Debug, Default)]
pub(crate) struct ListingProfileSnapshot {
    remote_prefixes: Vec<PathBuf>,
    mounts: Vec<MountInfoEntry>,
}

impl ListingProfileSnapshot {
    pub(crate) fn path_uses_remote_listing(&self, path: &Path) -> bool {
        self.remote_prefixes
            .iter()
            .any(|prefix| path.starts_with(prefix))
            || filesystem_type_for_path_from_mounts(path, &self.mounts)
                .is_some_and(|fs_type| filesystem_type_is_remote(&fs_type))
    }
}

impl ListingProfile {
    fn local(filesystem: String) -> Self {
        Self {
            remote: false,
            filesystem,
        }
    }

    fn remote(filesystem: String) -> Self {
        Self {
            remote: true,
            filesystem,
        }
    }
}

pub fn run_list(args: &[String]) -> Result<(), String> {
    let (dir, show_hidden, sort_field, sort_asc, folders_first, preview_mode) =
        parse_list_args_with_preview(args)?;
    if dir == Path::new("trash://") || dir == Path::new("trash:///") {
        println!("{}", crate::utility::list_trash_entries_json()?);
        return Ok(());
    }
    let entries = read_sorted_entries_with_preview(
        dir,
        show_hidden,
        sort_field,
        sort_asc,
        folders_first,
        preview_mode,
    )?;
    println!("{}", json::array(&entries, entry_to_json));
    Ok(())
}

pub fn run_search(args: &[String]) -> Result<(), String> {
    if args.len() < 6 {
        return Err(
            "expected: <path> <query> <show_hidden> <sort_field> <sort_asc> <folders_first>".into(),
        );
    }

    let dir = Path::new(&args[0]);
    let query = args[1].trim().to_lowercase();
    let show_hidden = args[2] == "1";
    let sort_field = &args[3];
    let sort_asc = args[4] == "1";
    let folders_first = args[5] == "1";
    let preview_mode = parse_preview_mode_arg(&args[6..])?;

    let profile = path_listing_profile(dir);
    // The file index answers names and contents at once; it skips hidden
    // items, so showing them needs the walk.
    let indexed = if !profile.remote && !show_hidden && query.chars().count() >= 2 {
        crate::index_search::search(dir, args[1].trim(), SEARCH_MAX_RESULTS as u32)
    } else {
        None
    };
    let mut entries = if let Some(paths) = indexed {
        paths
            .iter()
            .filter_map(|path| entry_for_path(path, preview_mode))
            .collect()
    } else if profile.remote {
        read_dir_sequential(dir, show_hidden, &profile)?
            .into_iter()
            .filter(|entry| query.is_empty() || entry.name.to_lowercase().contains(&query))
            .collect()
    } else {
        let mut local_entries = Vec::new();
        search_dir_recursive_with_preview(
            dir,
            dir,
            show_hidden,
            &query,
            0,
            preview_mode,
            &mut local_entries,
        )?;
        local_entries
    };
    sort_entries_in_place(&mut entries, sort_field, sort_asc, folders_first);
    println!("{}", json::array(&entries, entry_to_json));
    Ok(())
}

pub fn parse_list_args(args: &[String]) -> Result<(&Path, bool, &str, bool, bool), String> {
    if args.len() < 5 {
        return Err(
            "expected: <path> <show_hidden> <sort_field> <sort_asc> <folders_first>".into(),
        );
    }
    Ok((
        Path::new(&args[0]),
        args[1] == "1",
        &args[2],
        args[3] == "1",
        args[4] == "1",
    ))
}

pub fn read_sorted_entries(
    dir: &Path,
    show_hidden: bool,
    sort_field: &str,
    sort_asc: bool,
    folders_first: bool,
) -> Result<Vec<Entry>, String> {
    read_sorted_entries_with_preview(
        dir,
        show_hidden,
        sort_field,
        sort_asc,
        folders_first,
        PreviewMode::Direct,
    )
}

fn read_sorted_entries_with_preview(
    dir: &Path,
    show_hidden: bool,
    sort_field: &str,
    sort_asc: bool,
    folders_first: bool,
    preview_mode: PreviewMode,
) -> Result<Vec<Entry>, String> {
    let profile = path_listing_profile(dir);
    let mut entries = if profile.remote {
        read_dir_sequential(dir, show_hidden, &profile)?
    } else {
        read_dir_parallel(dir, show_hidden, preview_mode)?
    };
    sort_entries_in_place(&mut entries, sort_field, sort_asc, folders_first);
    Ok(entries)
}

fn parse_list_args_with_preview(
    args: &[String],
) -> Result<(&Path, bool, &str, bool, bool, PreviewMode), String> {
    let (dir, show_hidden, sort_field, sort_asc, folders_first) = parse_list_args(args)?;
    let preview_mode = parse_preview_mode_arg(args.get(5..).unwrap_or(&[]))?;
    Ok((
        dir,
        show_hidden,
        sort_field,
        sort_asc,
        folders_first,
        preview_mode,
    ))
}

fn parse_preview_mode_arg(args: &[String]) -> Result<PreviewMode, String> {
    let mut mode = PreviewMode::Direct;
    let mut i = 0;
    while i < args.len() {
        let arg = &args[i];
        if let Some(value) = arg.strip_prefix("--preview-mode=") {
            mode = PreviewMode::parse(value)
                .ok_or_else(|| format!("invalid --preview-mode: {value}"))?;
            i += 1;
        } else if arg == "--preview-mode" {
            let value = args
                .get(i + 1)
                .ok_or_else(|| "missing value for --preview-mode".to_string())?;
            mode = PreviewMode::parse(value)
                .ok_or_else(|| format!("invalid --preview-mode: {value}"))?;
            i += 2;
        } else {
            i += 1;
        }
    }
    Ok(mode)
}

fn read_dir_parallel(
    dir: &Path,
    show_hidden: bool,
    preview_mode: PreviewMode,
) -> Result<Vec<Entry>, String> {
    let raw: Vec<_> = fs::read_dir(dir)
        .map_err(|e| format!("failed to read {}: {e}", dir.display()))?
        .filter_map(|r| r.ok())
        .collect();

    Ok(raw
        .into_par_iter()
        .filter_map(|item| entry_from_dir_item(item, show_hidden, preview_mode))
        .collect())
}

fn entry_from_dir_item(
    item: fs::DirEntry,
    show_hidden: bool,
    preview_mode: PreviewMode,
) -> Option<Entry> {
    let path = item.path();
    let file_type = item.file_type().ok()?;
    let is_symlink = file_type.is_symlink();
    let (meta, is_dir, symlink_broken) = if is_symlink {
        match fs::metadata(&path) {
            Ok(target_meta) => {
                let is_dir = target_meta.is_dir();
                (target_meta, is_dir, false)
            }
            Err(_) => {
                let link_meta = fs::symlink_metadata(&path).ok()?;
                (link_meta, false, true)
            }
        }
    } else {
        let meta = item.metadata().ok()?;
        let is_dir = meta.is_dir();
        (meta, is_dir, false)
    };
    let name = item.file_name().to_string_lossy().into_owned();
    let is_hidden = name.starts_with('.');
    if !show_hidden && is_hidden {
        return None;
    }
    Some(entry_from_parts_with_link_state(
        name,
        path.as_path(),
        meta,
        is_dir,
        is_hidden,
        preview_mode,
        is_symlink,
        symlink_broken,
    ))
}

fn read_dir_sequential(
    dir: &Path,
    show_hidden: bool,
    profile: &ListingProfile,
) -> Result<Vec<Entry>, String> {
    let iter = fs::read_dir(dir).map_err(|e| format!("failed to read {}: {e}", dir.display()))?;
    let mut entries = Vec::new();
    for item in iter.filter_map(|r| r.ok()) {
        if let Some(entry) = entry_from_remote_dir_item(item, show_hidden, profile) {
            entries.push(entry);
        }
    }
    Ok(entries)
}

fn entry_from_remote_dir_item(
    item: fs::DirEntry,
    show_hidden: bool,
    profile: &ListingProfile,
) -> Option<Entry> {
    let name = item.file_name().to_string_lossy().into_owned();
    let is_hidden = name.starts_with('.');
    if !show_hidden && is_hidden {
        return None;
    }
    let file_type = item.file_type().ok();
    let is_dir = file_type.map(|kind| kind.is_dir()).unwrap_or(false);
    let is_symlink = file_type.map(|kind| kind.is_symlink()).unwrap_or(false);
    Some(entry_from_remote_parts(
        name,
        item.path().as_path(),
        is_dir,
        is_hidden,
        profile,
        is_symlink,
    ))
}

fn search_dir_recursive(
    root: &Path,
    dir: &Path,
    show_hidden: bool,
    query: &str,
    depth: usize,
    out: &mut Vec<Entry>,
) -> Result<(), String> {
    search_dir_recursive_with_preview(
        root,
        dir,
        show_hidden,
        query,
        depth,
        PreviewMode::Direct,
        out,
    )
}

fn search_dir_recursive_with_preview(
    root: &Path,
    dir: &Path,
    show_hidden: bool,
    query: &str,
    depth: usize,
    preview_mode: PreviewMode,
    out: &mut Vec<Entry>,
) -> Result<(), String> {
    if depth > SEARCH_MAX_DEPTH || out.len() >= SEARCH_MAX_RESULTS {
        return Ok(());
    }

    let iter = match fs::read_dir(dir) {
        Ok(iter) => iter,
        Err(_) => return Ok(()),
    };

    for item in iter.filter_map(|r| r.ok()) {
        if out.len() >= SEARCH_MAX_RESULTS {
            break;
        }

        let path = item.path();
        let file_type = match item.file_type() {
            Ok(file_type) => file_type,
            Err(_) => continue,
        };
        let is_symlink = file_type.is_symlink();
        let (meta, is_dir, symlink_broken) = if is_symlink {
            match fs::metadata(&path) {
                Ok(target_meta) => {
                    let is_dir = target_meta.is_dir();
                    (target_meta, is_dir, false)
                }
                Err(_) => match fs::symlink_metadata(&path) {
                    Ok(link_meta) => (link_meta, false, true),
                    Err(_) => continue,
                },
            }
        } else {
            let meta = match item.metadata() {
                Ok(meta) => meta,
                Err(_) => continue,
            };
            let is_dir = meta.is_dir();
            (meta, is_dir, false)
        };
        let should_descend = !is_symlink && is_dir;
        let name = item.file_name().to_string_lossy().into_owned();
        let is_hidden = name.starts_with('.');

        if !show_hidden && is_hidden {
            continue;
        }

        if query.is_empty() || name.to_lowercase().contains(query) {
            out.push(entry_from_parts_with_link_state(
                name,
                &path,
                meta,
                is_dir,
                is_hidden,
                preview_mode,
                is_symlink,
                symlink_broken,
            ));
        }

        if should_descend && depth < SEARCH_MAX_DEPTH && !should_prune_search_dir(root, &path) {
            let _ = search_dir_recursive_with_preview(
                root,
                &path,
                show_hidden,
                query,
                depth + 1,
                preview_mode,
                out,
            );
        }
    }

    Ok(())
}

/// The listing entry for one path, following a symlink to describe its target.
fn entry_for_path(path: &Path, preview_mode: PreviewMode) -> Option<Entry> {
    let name = path.file_name()?.to_string_lossy().into_owned();
    let is_hidden = name.starts_with('.');
    let link = fs::symlink_metadata(path).ok()?;
    let is_symlink = link.file_type().is_symlink();
    let (meta, symlink_broken) = match is_symlink.then(|| fs::metadata(path)) {
        Some(Ok(target)) => (target, false),
        Some(Err(_)) => (link, true),
        None => (link, false),
    };
    let is_dir = meta.is_dir();
    Some(entry_from_parts_with_link_state(
        name,
        path,
        meta,
        is_dir,
        is_hidden,
        preview_mode,
        is_symlink,
        symlink_broken,
    ))
}

fn should_prune_search_dir(root: &Path, path: &Path) -> bool {
    if path == root || path_is_compat_runtime_dir(root) {
        return false;
    }
    path_is_compat_runtime_dir(path)
}

fn path_is_compat_runtime_dir(path: &Path) -> bool {
    path_has_component_suffix(path, &["drive_c", "windows"])
        || (path_has_proton_runtime_hint(path)
            && (path_has_component_suffix(path, &["files", "lib", "wine"])
                || path_has_component_suffix(path, &["files", "share", "default_pfx"])))
}

fn path_has_component_suffix(path: &Path, suffix: &[&str]) -> bool {
    let components: Vec<_> = path
        .components()
        .filter_map(|component| component.as_os_str().to_str())
        .collect();
    components.len() >= suffix.len()
        && components[components.len() - suffix.len()..]
            .iter()
            .zip(suffix.iter())
            .all(|(component, expected)| component.eq_ignore_ascii_case(expected))
}

fn path_has_proton_runtime_hint(path: &Path) -> bool {
    path.components()
        .filter_map(|component| component.as_os_str().to_str())
        .any(|component| {
            let lower = component.to_ascii_lowercase();
            lower == "proton"
                || lower.starts_with("proton-")
                || lower.starts_with("ge-proton")
                || lower == "umu-default"
                || lower == "umu"
        })
}

fn entry_from_parts(
    name: String,
    path: &Path,
    meta: fs::Metadata,
    is_dir: bool,
    is_hidden: bool,
    preview_mode: PreviewMode,
) -> Entry {
    entry_from_parts_with_link_state(
        name,
        path,
        meta,
        is_dir,
        is_hidden,
        preview_mode,
        false,
        false,
    )
}

fn entry_from_parts_with_link_state(
    name: String,
    path: &Path,
    meta: fs::Metadata,
    is_dir: bool,
    is_hidden: bool,
    preview_mode: PreviewMode,
    is_symlink: bool,
    symlink_broken: bool,
) -> Entry {
    let modified_ms = meta
        .modified()
        .ok()
        .and_then(|t| t.duration_since(UNIX_EPOCH).ok())
        .map(|d| d.as_millis() as i64)
        .unwrap_or(0);

    let (preview_url, preview_tier) = preview_for_mode(
        path,
        is_dir,
        modified_ms,
        if is_dir { 0 } else { meta.len() },
        preview_mode,
    );
    Entry {
        kind: file_kind(path, is_dir),
        preview_url,
        preview_tier,
        name,
        path: path.to_string_lossy().into_owned(),
        is_dir,
        executable: !symlink_broken && is_executable(&meta, is_dir),
        is_hidden,
        is_symlink,
        symlink_broken,
        size: if is_dir { 0 } else { meta.len() as i64 },
        modified_ms,
        remote: false,
        metadata_limited: false,
        filesystem: String::new(),
        icon_names: visual_icon::listing_icon_names(
            path,
            is_dir,
            is_symlink,
            if is_dir { 0 } else { meta.len() },
        ),
    }
}

// A local image shows its cached XDG thumbnail when one is valid: it decodes at thumbnail size instead of the
// original. Otherwise the original is the direct preview, which the thumbnail batch upgrades later.
fn preview_for_mode(
    path: &Path,
    is_dir: bool,
    modified_ms: i64,
    size: u64,
    mode: PreviewMode,
) -> (String, String) {
    match mode {
        PreviewMode::None => (String::new(), String::new()),
        PreviewMode::Direct => {
            if !is_dir {
                if let Ok(root) = crate::thumbnail_cache::thumbnail_root() {
                    if let Some((tier, url)) =
                        thumbnails::listing_cached_preview(&root, path, modified_ms, size)
                    {
                        return (url, tier.to_string());
                    }
                }
            }
            let url = thumbnails::preview_url(path, is_dir, modified_ms, size);
            let tier = if url.is_empty() { "" } else { "direct" };
            (url, tier.to_string())
        }
    }
}

fn entry_from_remote_parts(
    name: String,
    path: &Path,
    is_dir: bool,
    is_hidden: bool,
    profile: &ListingProfile,
    is_symlink: bool,
) -> Entry {
    Entry {
        kind: file_kind(path, is_dir),
        preview_url: String::new(),
        name,
        path: path.to_string_lossy().into_owned(),
        is_dir,
        executable: false,
        is_hidden,
        is_symlink,
        symlink_broken: false,
        size: if is_dir { 0 } else { -1 },
        modified_ms: 0,
        remote: true,
        metadata_limited: true,
        filesystem: profile.filesystem.clone(),
        icon_names: Vec::new(),
        preview_tier: String::new(),
    }
}

fn sort_entries_in_place(entries: &mut [Entry], field: &str, asc: bool, folders_first: bool) {
    let mut decorated: Vec<_> = entries
        .iter()
        .cloned()
        .map(|entry| SortEntry {
            name_lower: entry.name.to_lowercase(),
            kind_lower: entry.kind.to_lowercase(),
            entry,
        })
        .collect();
    decorated.sort_unstable_by(|a, b| sort_decorated_entries(a, b, field, asc, folders_first));
    for (target, sorted) in entries.iter_mut().zip(decorated) {
        *target = sorted.entry;
    }
}

struct SortEntry {
    entry: Entry,
    name_lower: String,
    kind_lower: String,
}

fn sort_decorated_entries(
    a: &SortEntry,
    b: &SortEntry,
    field: &str,
    asc: bool,
    folders_first: bool,
) -> Ordering {
    if folders_first && a.entry.is_dir != b.entry.is_dir {
        return if a.entry.is_dir {
            Ordering::Less
        } else {
            Ordering::Greater
        };
    }
    let ord = match field {
        "date" => a.entry.modified_ms.cmp(&b.entry.modified_ms),
        "size" => a.entry.size.cmp(&b.entry.size),
        "kind" => a.kind_lower.cmp(&b.kind_lower),
        _ => a.name_lower.cmp(&b.name_lower),
    }
    .then_with(|| a.name_lower.cmp(&b.name_lower));
    if asc { ord } else { ord.reverse() }
}

fn entry_to_json(e: &Entry) -> String {
    let file_url = json::file_url(Path::new(&e.path));
    format!(
        "{{\"fileName\":\"{}\",\"filePath\":\"{}\",\"fileUrl\":\"{}\",\
         \"fileIsDir\":{},\"fileExecutable\":{},\"fileHidden\":{},\
         \"fileIsSymlink\":{},\"fileSymlinkBroken\":{},\"fileSize\":{},\"fileModified\":{},\
         \"fileKind\":\"{}\",\"filePreviewUrl\":\"{}\",\
         \"fileRemote\":{},\"fileMetadataLimited\":{},\"fileFilesystem\":\"{}\",\
         \"fileIconNames\":[{}],\"filePreviewTier\":\"{}\"}}",
        json::escape(&e.name),
        json::escape(&e.path),
        json::escape(&file_url),
        e.is_dir,
        e.executable,
        e.is_hidden,
        e.is_symlink,
        e.symlink_broken,
        e.size,
        e.modified_ms,
        json::escape(&e.kind),
        json::escape(&e.preview_url),
        e.remote,
        e.metadata_limited,
        json::escape(&e.filesystem),
        e.icon_names
            .iter()
            .map(|name| format!("\"{}\"", json::escape(name)))
            .collect::<Vec<_>>()
            .join(","),
        json::escape(&e.preview_tier),
    )
}

pub fn path_uses_remote_listing(path: &Path) -> bool {
    path_listing_profile(path).remote
}

pub(crate) fn capture_listing_profile() -> ListingProfileSnapshot {
    ListingProfileSnapshot {
        remote_prefixes: remote_listing_prefixes(),
        mounts: mountinfo_entries().unwrap_or_default(),
    }
}

fn path_listing_profile(path: &Path) -> ListingProfile {
    if path_has_remote_prefix_hint(path) {
        return ListingProfile::remote("path-hint".to_string());
    }

    let Some(fs_type) = filesystem_type_for_path(path) else {
        return ListingProfile::local(String::new());
    };

    if filesystem_type_is_remote(&fs_type) {
        ListingProfile::remote(fs_type)
    } else {
        ListingProfile::local(fs_type)
    }
}

fn path_has_remote_prefix_hint(path: &Path) -> bool {
    remote_listing_prefixes()
        .iter()
        .any(|prefix| path.starts_with(prefix))
}

fn remote_listing_prefixes() -> Vec<PathBuf> {
    let runtime_dir = env::var("XDG_RUNTIME_DIR")
        .map(PathBuf::from)
        .unwrap_or_else(|_| PathBuf::from(format!("/run/user/{}", current_uid())));
    let mut prefixes = vec![runtime_dir.join("gvfs")];
    prefixes.extend(
        env::var("ASTREA_EXPLORER_REMOTE_PREFIXES")
            .unwrap_or_default()
            .split(':')
            .map(str::trim)
            .filter(|value| !value.is_empty())
            .map(PathBuf::from),
    );
    prefixes
}

fn path_matches_remote_prefixes(path: &Path, prefixes: &str) -> bool {
    prefixes
        .split(':')
        .map(str::trim)
        .filter(|value| !value.is_empty())
        .any(|prefix| path.starts_with(Path::new(prefix)))
}

#[cfg(unix)]
fn current_uid() -> u32 {
    unsafe extern "C" {
        fn getuid() -> u32;
    }
    unsafe { getuid() }
}

#[cfg(not(unix))]
fn current_uid() -> u32 {
    0
}

fn filesystem_type_for_path(path: &Path) -> Option<String> {
    let query = if path.as_os_str().is_empty() {
        Path::new("/")
    } else {
        path
    };
    let mounts = mountinfo_entries()?;
    filesystem_type_for_path_from_mounts(query, &mounts)
}

fn mountinfo_entries() -> Option<Vec<MountInfoEntry>> {
    env::var("ASTREA_MOUNTINFO")
        .ok()
        .or_else(|| fs::read_to_string("/proc/self/mountinfo").ok())
        .map(|mountinfo| parse_mountinfo_entries(&mountinfo))
}

fn filesystem_type_for_path_from_mounts(query: &Path, mounts: &[MountInfoEntry]) -> Option<String> {
    let mut best_mount_len = 0usize;
    let mut best_fs_type = None;

    for mount in mounts {
        if query.starts_with(&mount.mount_point) {
            let mount_len = mount.mount_point.as_os_str().len();
            if mount_len >= best_mount_len {
                best_mount_len = mount_len;
                best_fs_type = Some(mount.fs_type.clone());
            }
        }
    }

    best_fs_type
}

fn parse_mountinfo_entries(mountinfo: &str) -> Vec<MountInfoEntry> {
    let mut entries = Vec::new();
    for line in mountinfo.lines() {
        let Some((left, right)) = line.split_once(" - ") else {
            continue;
        };
        let Some(mount_point_raw) = left.split_whitespace().nth(4) else {
            continue;
        };
        let Some(fs_type) = right.split_whitespace().next() else {
            continue;
        };

        let mount_point = PathBuf::from(decode_mountinfo_field(mount_point_raw));
        entries.push(MountInfoEntry {
            mount_point,
            fs_type: fs_type.to_string(),
        });
    }
    entries
}

#[cfg(test)]
pub(crate) fn listing_profile_from_mountinfo(mountinfo: &str) -> ListingProfileSnapshot {
    ListingProfileSnapshot {
        remote_prefixes: Vec::new(),
        mounts: parse_mountinfo_entries(mountinfo),
    }
}

fn decode_mountinfo_field(value: &str) -> String {
    let mut out = String::with_capacity(value.len());
    let mut chars = value.chars().peekable();
    while let Some(ch) = chars.next() {
        if ch != '\\' {
            out.push(ch);
            continue;
        }

        let mut octal = String::new();
        for _ in 0..3 {
            if let Some(next) = chars.peek().copied() {
                if ('0'..='7').contains(&next) {
                    octal.push(next);
                    chars.next();
                }
            }
        }
        if octal.len() == 3 {
            if let Ok(byte) = u8::from_str_radix(&octal, 8) {
                out.push(byte as char);
                continue;
            }
        }
        out.push('\\');
        out.push_str(&octal);
    }
    out
}

fn filesystem_type_is_remote(fs_type: &str) -> bool {
    let fs = fs_type.trim().to_ascii_lowercase();
    if fs.is_empty() {
        return false;
    }
    if fs == "rclone" || fs.contains("rclone") {
        return true;
    }
    matches!(
        fs.as_str(),
        "sshfs"
            | "fuse.sshfs"
            | "davfs"
            | "davfs2"
            | "fuse.davfs"
            | "cifs"
            | "smb3"
            | "nfs"
            | "nfs4"
            | "9p"
            | "fuse.gvfsd-fuse"
            | "gvfsd-fuse"
            | "mtpfs"
            | "fuse.mtpfs"
            | "gphotofs"
            | "fuse.gphotofs"
    )
}

fn is_executable(meta: &fs::Metadata, is_dir: bool) -> bool {
    if is_dir {
        return false;
    }
    #[cfg(unix)]
    {
        meta.permissions().mode() & 0o111 != 0
    }
    #[cfg(not(unix))]
    {
        false
    }
}

fn file_kind(path: &Path, is_dir: bool) -> String {
    if is_dir {
        return "Pasta".into();
    }
    match path.extension().and_then(|e| e.to_str()) {
        Some(e) if !e.is_empty() => e.to_uppercase(),
        _ => "Arquivo".into(),
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::fs;

    #[test]
    fn entry_json_uses_encoded_file_url() {
        let root =
            std::env::temp_dir().join(format!("astrea-entry-url-test-{}", std::process::id()));
        let _ = fs::remove_dir_all(&root);
        fs::create_dir_all(&root).unwrap();
        let path = root.join("a # b 😀.txt");
        fs::write(&path, "x").unwrap();
        let meta = fs::metadata(&path).unwrap();
        let entry = entry_from_parts(
            "a # b 😀.txt".to_string(),
            &path,
            meta,
            false,
            false,
            PreviewMode::Direct,
        );
        let body = entry_to_json(&entry);
        let raw_file_url = format!("\"fileUrl\":\"file://{}\"", path.to_string_lossy());

        assert!(body.contains("%20%23%20b%20%F0%9F%98%80.txt"));
        assert!(!body.contains(&raw_file_url));
        let _ = fs::remove_dir_all(root);
    }

    #[test]
    fn preview_mode_parser_defaults_to_direct_and_accepts_flag_forms() {
        assert_eq!(parse_preview_mode_arg(&[]).unwrap(), PreviewMode::Direct);
        assert_eq!(
            parse_preview_mode_arg(&["--preview-mode".into(), "none".into()]).unwrap(),
            PreviewMode::None
        );
        assert_eq!(
            parse_preview_mode_arg(&["--preview-mode=direct".into()]).unwrap(),
            PreviewMode::Direct
        );
        assert!(parse_preview_mode_arg(&["--preview-mode=cached".into()]).is_err());
        assert!(parse_preview_mode_arg(&["--preview-mode=full".into()]).is_err());
        assert!(parse_preview_mode_arg(&["--preview-mode=bad".into()]).is_err());
    }

    #[test]
    fn preview_mode_none_keeps_schema_but_omits_preview_url() {
        let root = std::env::temp_dir().join(format!(
            "astrea-entry-preview-none-test-{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&root);
        fs::create_dir_all(&root).unwrap();
        let path = root.join("photo.png");
        fs::write(&path, "x").unwrap();
        let meta = fs::metadata(&path).unwrap();

        let entry = entry_from_parts(
            "photo.png".to_string(),
            &path,
            meta,
            false,
            false,
            PreviewMode::None,
        );
        let body = entry_to_json(&entry);

        assert_eq!(entry.preview_url, "");
        assert!(body.contains("\"filePreviewUrl\":\"\""));
        assert_eq!(entry.name, "photo.png");
        let _ = fs::remove_dir_all(root);
    }

    #[test]
    fn direct_listing_policy_ignores_valid_or_corrupt_cached_previews() {
        let root = std::env::temp_dir().join(format!(
            "astrea-entry-preview-direct-test-{}",
            std::process::id()
        ));
        let cache = root.join("cache").join("normal");
        let _ = fs::remove_dir_all(&root);
        fs::create_dir_all(&cache).unwrap();

        let image_path = root.join("photo.png");
        let video_path = root.join("clip.mp4");
        fs::write(&image_path, b"not decoded during listing").unwrap();
        fs::write(&video_path, b"video fixture").unwrap();
        fs::write(cache.join("cached.png"), b"corrupt cached PNG").unwrap();

        let direct_image = entry_from_parts(
            "photo.png".to_string(),
            &image_path,
            fs::metadata(&image_path).unwrap(),
            false,
            false,
            PreviewMode::Direct,
        );
        let direct_video = entry_from_parts(
            "clip.mp4".to_string(),
            &video_path,
            fs::metadata(&video_path).unwrap(),
            false,
            false,
            PreviewMode::Direct,
        );
        let none_image = entry_from_parts(
            "photo.png".to_string(),
            &image_path,
            fs::metadata(&image_path).unwrap(),
            false,
            false,
            PreviewMode::None,
        );

        assert!(direct_image.preview_url.contains("sourceVersion="));
        assert!(direct_image.preview_url.contains("cacheTier=direct"));
        assert!(direct_video.preview_url.is_empty());
        assert!(none_image.preview_url.is_empty());

        let _ = fs::remove_dir_all(root);
    }

    #[test]
    fn recursive_search_preserves_selected_preview_mode() {
        let root = std::env::temp_dir().join(format!(
            "astrea-entry-search-preview-mode-{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&root);
        fs::create_dir_all(&root).unwrap();
        fs::write(root.join("photo.png"), b"image fixture").unwrap();
        fs::write(root.join("clip.mp4"), b"video fixture").unwrap();

        let mut none_entries = Vec::new();
        search_dir_recursive_with_preview(
            &root,
            &root,
            true,
            "",
            0,
            PreviewMode::None,
            &mut none_entries,
        )
        .unwrap();
        assert!(
            none_entries
                .iter()
                .all(|entry| entry.preview_url.is_empty())
        );

        let mut direct_entries = Vec::new();
        search_dir_recursive_with_preview(
            &root,
            &root,
            true,
            "",
            0,
            PreviewMode::Direct,
            &mut direct_entries,
        )
        .unwrap();
        assert!(direct_entries.iter().any(|entry| {
            entry.path.ends_with("photo.png") && entry.preview_url.contains("cacheTier=direct")
        }));
        assert!(
            direct_entries
                .iter()
                .any(|entry| entry.path.ends_with("clip.mp4") && entry.preview_url.is_empty())
        );

        let _ = fs::remove_dir_all(root);
    }

    #[test]
    fn initial_listing_does_not_validate_cached_png() {
        use crate::thumbnail_cache::{
            SourceVersion, ThumbnailTier, canonical_uri, tier_path, write_standard_thumbnail,
        };

        let root = std::env::temp_dir().join(format!(
            "astrea-entry-initial-listing-cache-boundary-{}",
            std::process::id()
        ));
        let cache_home = root.parent().unwrap().join(format!(
            "astrea-entry-initial-listing-xdg-cache-{}",
            std::process::id()
        ));
        let cache = cache_home.join("thumbnails");
        let _ = fs::remove_dir_all(&root);
        fs::create_dir_all(&root).unwrap();
        fs::create_dir_all(&cache).unwrap();

        let image_path = root.join("photo.png");
        let corrupt_image_path = root.join("corrupt.png");
        let video_path = root.join("clip.mp4");
        let pdf_path = root.join("document.pdf");
        let uncached_video = root.join("uncached.mp4");
        for path in [&image_path, &corrupt_image_path] {
            let file = fs::File::create(path).unwrap();
            let mut encoder = png::Encoder::new(std::io::BufWriter::new(file), 1, 1);
            encoder.set_color(png::ColorType::Rgba);
            encoder.set_depth(png::BitDepth::Eight);
            let mut writer = encoder.write_header().unwrap();
            writer.write_image_data(&[255, 0, 0, 255]).unwrap();
        }
        fs::write(&video_path, b"video fixture").unwrap();
        fs::write(&uncached_video, b"video fixture").unwrap();
        fs::write(&pdf_path, b"PDF fixture").unwrap();

        let image_version = SourceVersion::from_metadata(&fs::metadata(&image_path).unwrap());
        let image_uri = canonical_uri(&image_path).unwrap();
        write_standard_thumbnail(
            &image_path,
            &tier_path(&cache, ThumbnailTier::Normal, &image_uri),
            &image_uri,
            image_version,
            Some("image/png"),
        )
        .unwrap();

        let corrupt_uri = canonical_uri(&corrupt_image_path).unwrap();
        let corrupt_cache = tier_path(&cache, ThumbnailTier::Normal, &corrupt_uri);
        fs::create_dir_all(corrupt_cache.parent().unwrap()).unwrap();
        fs::write(&corrupt_cache, b"truncated cached PNG").unwrap();

        let video_version = SourceVersion::from_metadata(&fs::metadata(&video_path).unwrap());
        let video_uri = canonical_uri(&video_path).unwrap();
        write_standard_thumbnail(
            &image_path,
            &tier_path(&cache, ThumbnailTier::Normal, &video_uri),
            &video_uri,
            video_version,
            Some("video/mp4"),
        )
        .unwrap();

        let pdf_version = SourceVersion::from_metadata(&fs::metadata(&pdf_path).unwrap());
        let pdf_uri = canonical_uri(&pdf_path).unwrap();
        write_standard_thumbnail(
            &image_path,
            &tier_path(&cache, ThumbnailTier::Normal, &pdf_uri),
            &pdf_uri,
            pdf_version,
            Some("application/pdf"),
        )
        .unwrap();

        let old_xdg = std::env::var_os("XDG_CACHE_HOME");
        let old_home = std::env::var_os("HOME");
        unsafe {
            std::env::set_var("XDG_CACHE_HOME", &cache_home);
            std::env::set_var("HOME", root.join("home"));
        }

        crate::thumbnail_cache::reset_full_validation_count(&cache);
        let entries =
            read_sorted_entries_with_preview(&root, true, "name", true, false, PreviewMode::Direct)
                .unwrap();

        let validation_count = crate::thumbnail_cache::full_validation_count();
        match old_xdg {
            Some(value) => unsafe { std::env::set_var("XDG_CACHE_HOME", value) },
            None => unsafe { std::env::remove_var("XDG_CACHE_HOME") },
        }
        match old_home {
            Some(value) => unsafe { std::env::set_var("HOME", value) },
            None => unsafe { std::env::remove_var("HOME") },
        }

        assert_eq!(validation_count, 0);
        assert_eq!(entries.len(), 5);
        // A valid cached thumbnail is listed at once; a truncated one falls back to the direct original.
        let photo = entries
            .iter()
            .find(|entry| entry.path.ends_with("photo.png"))
            .unwrap();
        assert!(photo.preview_url.contains("/normal/"));
        assert!(photo.preview_url.contains("cacheTier=normal"));
        assert_eq!(photo.preview_tier, "normal");
        let corrupt = entries
            .iter()
            .find(|entry| entry.path.ends_with("corrupt.png"))
            .unwrap();
        assert!(corrupt.preview_url.contains("cacheTier=direct"));
        assert_eq!(corrupt.preview_tier, "direct");
        // Background-prepared video/PDF thumbnails are available without running a generator.
        for filename in ["clip.mp4", "document.pdf"] {
            let cached = entries.iter().find(|entry| entry.path.ends_with(filename)).unwrap();
            assert!(cached.preview_url.contains("cacheTier=normal"));
            assert_eq!(cached.preview_tier, "normal");
        }
        assert!(entries.iter().find(|entry| entry.path.ends_with("uncached.mp4")).unwrap().preview_url.is_empty());

        let _ = fs::remove_dir_all(root);
        let _ = fs::remove_dir_all(cache_home);
    }

    #[test]
    fn sorting_is_case_insensitive_without_touching_display_names() {
        let mut entries = vec![
            test_entry("banana.txt", false, "TXT", 10, 1),
            test_entry("Apricot.txt", false, "TXT", 10, 2),
            test_entry("apple.txt", true, "Pasta", 0, 3),
        ];

        sort_entries_in_place(&mut entries, "name", true, true);

        assert_eq!(entries[0].name, "apple.txt");
        assert_eq!(entries[1].name, "Apricot.txt");
        assert_eq!(entries[2].name, "banana.txt");
    }

    #[test]
    fn mountinfo_parser_selects_deepest_matching_mount_once_parsed() {
        let mounts = parse_mountinfo_entries(
            "1 0 0:1 / / rw - ext4 /dev/root rw\n\
             2 1 0:2 / /mnt/Remote\\040Drive rw - fuse.sshfs host rw\n\
             3 1 0:3 / /mnt/Remote\\040Drive/sub rw - nfs server rw\n",
        );

        assert_eq!(
            filesystem_type_for_path_from_mounts(Path::new("/mnt/Remote Drive/file"), &mounts),
            Some("fuse.sshfs".to_string())
        );
        assert_eq!(
            filesystem_type_for_path_from_mounts(Path::new("/mnt/Remote Drive/sub/file"), &mounts),
            Some("nfs".to_string())
        );
    }

    fn test_entry(name: &str, is_dir: bool, kind: &str, size: i64, modified_ms: i64) -> Entry {
        Entry {
            name: name.to_string(),
            path: format!("/tmp/{name}"),
            is_dir,
            executable: false,
            is_hidden: false,
            is_symlink: false,
            symlink_broken: false,
            size,
            modified_ms,
            kind: kind.to_string(),
            preview_url: String::new(),
            remote: false,
            metadata_limited: false,
            filesystem: String::new(),
            icon_names: Vec::new(),
            preview_tier: String::new(),
        }
    }

    #[test]
    fn rclone_and_network_filesystems_use_remote_listing_profile() {
        for fs_type in [
            "fuse.rclone",
            "rclone",
            "fuse.sshfs",
            "davfs",
            "cifs",
            "nfs4",
        ] {
            assert!(
                filesystem_type_is_remote(fs_type),
                "{fs_type} should be remote"
            );
        }

        for fs_type in ["ext4", "btrfs", "xfs", "tmpfs"] {
            assert!(
                !filesystem_type_is_remote(fs_type),
                "{fs_type} should stay local"
            );
        }
    }

    #[test]
    fn remote_entries_avoid_preview_and_expensive_metadata_fields() {
        let root = std::env::temp_dir().join(format!(
            "astrea-entry-remote-profile-test-{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&root);
        fs::create_dir_all(&root).unwrap();
        let path = root.join("photo.png");
        fs::write(&path, "x").unwrap();

        let profile = ListingProfile::remote("fuse.rclone".to_string());
        let entry = entry_from_remote_parts(
            "photo.png".to_string(),
            &path,
            false,
            false,
            &profile,
            false,
        );
        let body = entry_to_json(&entry);

        assert!(entry.remote);
        assert!(entry.metadata_limited);
        assert_eq!(entry.size, -1);
        assert_eq!(entry.modified_ms, 0);
        assert_eq!(entry.preview_url, "");
        assert!(body.contains("\"fileRemote\":true"));
        assert!(body.contains("\"fileMetadataLimited\":true"));
        assert!(body.contains("\"fileFilesystem\":\"fuse.rclone\""));
        let _ = fs::remove_dir_all(root);
    }

    #[test]
    fn remote_prefix_hint_respects_path_boundaries() {
        assert!(path_matches_remote_prefixes(
            Path::new("/tmp/astrea-cloud/file.txt"),
            "/tmp/astrea-cloud"
        ));
        assert!(path_matches_remote_prefixes(
            Path::new("/tmp/astrea-cloud"),
            "/tmp/astrea-cloud"
        ));
        assert!(!path_matches_remote_prefixes(
            Path::new("/tmp/astrea-cloud-old/file.txt"),
            "/tmp/astrea-cloud"
        ));
    }

    #[test]
    #[cfg(unix)]
    fn recursive_search_skips_directory_symlinks() {
        use std::os::unix::fs::symlink;

        let root =
            std::env::temp_dir().join(format!("astrea-search-symlink-test-{}", std::process::id()));
        let _ = fs::remove_dir_all(&root);
        fs::create_dir_all(root.join("real_dir")).unwrap();
        fs::write(root.join("real_dir/hidden_match.txt"), "x").unwrap();
        symlink(root.join("real_dir"), root.join("dir_link")).unwrap();

        let mut entries = Vec::new();
        search_dir_recursive(&root, &root, true, "hidden_match", 0, &mut entries).unwrap();

        assert_eq!(entries.len(), 1);
        assert!(entries[0].path.ends_with("real_dir/hidden_match.txt"));
        let _ = fs::remove_dir_all(root);
    }

    #[test]
    #[cfg(unix)]
    fn recursive_search_keeps_directory_symlink_classification() {
        use std::os::unix::fs::symlink;

        let root = std::env::temp_dir().join(format!(
            "astrea-search-symlink-classification-test-{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&root);
        fs::create_dir_all(root.join("real_dir")).unwrap();
        symlink(root.join("real_dir"), root.join("dir_link")).unwrap();

        let mut entries = Vec::new();
        search_dir_recursive(&root, &root, true, "dir_link", 0, &mut entries).unwrap();

        assert_eq!(entries.len(), 1);
        assert!(entries[0].is_dir);
        assert!(entries[0].is_symlink);
        assert!(!entries[0].symlink_broken);
        let _ = fs::remove_dir_all(root);
    }

    #[test]
    #[cfg(unix)]
    fn normal_listing_keeps_file_symlink_identity_and_target_semantics() {
        use std::os::unix::fs::symlink;

        let root = std::env::temp_dir().join(format!(
            "astrea-list-file-symlink-test-{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&root);
        fs::create_dir_all(&root).unwrap();
        let target = root.join("target.sh");
        fs::write(&target, "#!/bin/sh\n").unwrap();
        let mut permissions = fs::metadata(&target).unwrap().permissions();
        permissions.set_mode(0o755);
        fs::set_permissions(&target, permissions).unwrap();
        let link = root.join("link.sh");
        symlink(&target, &link).unwrap();

        let entries = read_sorted_entries(&root, true, "name", true, false).unwrap();
        let entry = entries
            .iter()
            .find(|entry| entry.name == "link.sh")
            .unwrap();
        assert!(entry.is_symlink);
        assert!(!entry.symlink_broken);
        assert!(!entry.is_dir);
        assert!(entry.executable);
        let _ = fs::remove_dir_all(root);
    }

    #[test]
    #[cfg(unix)]
    fn normal_listing_keeps_broken_symlink_rows() {
        use std::os::unix::fs::symlink;

        let root = std::env::temp_dir().join(format!(
            "astrea-list-broken-symlink-test-{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&root);
        fs::create_dir_all(&root).unwrap();
        let link = root.join("broken-link");
        symlink("missing-target", &link).unwrap();

        let entries = read_sorted_entries(&root, true, "name", true, false).unwrap();
        let entry = entries
            .iter()
            .find(|entry| entry.name == "broken-link")
            .unwrap();
        assert!(entry.is_symlink);
        assert!(entry.symlink_broken);
        assert!(!entry.is_dir);
        assert!(!entry.executable);
        let _ = fs::remove_dir_all(root);
    }

    #[test]
    #[cfg(unix)]
    fn recursive_search_keeps_broken_symlink_rows() {
        use std::os::unix::fs::symlink;

        let root = std::env::temp_dir().join(format!(
            "astrea-search-broken-symlink-test-{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&root);
        fs::create_dir_all(&root).unwrap();
        symlink("missing-target", root.join("broken-link")).unwrap();

        let mut entries = Vec::new();
        search_dir_recursive(&root, &root, true, "broken-link", 0, &mut entries).unwrap();

        assert_eq!(entries.len(), 1);
        assert!(entries[0].is_symlink);
        assert!(entries[0].symlink_broken);
        let _ = fs::remove_dir_all(root);
    }

    #[test]
    fn recursive_search_prunes_compat_runtime_noise_from_parent_search() {
        let root = std::env::temp_dir().join(format!(
            "astrea-search-compat-prune-test-{}",
            std::process::id()
        ));
        let _ = fs::remove_dir_all(&root);
        let real = root.join("Steam");
        let compat_system32 = root.join("Games/Proton/drive_c/windows/system32");
        let compat_wine = root.join("Downloads/GE-Proton/files/lib/wine/x86_64-windows");
        let compat_default_pfx =
            root.join("Downloads/GE-Proton/files/share/default_pfx/drive_c/windows/system32");
        fs::create_dir_all(&real).unwrap();
        fs::create_dir_all(&compat_system32).unwrap();
        fs::create_dir_all(&compat_wine).unwrap();
        fs::create_dir_all(&compat_default_pfx).unwrap();
        fs::write(real.join("steam.exe"), "real").unwrap();
        fs::write(compat_system32.join("steam.exe"), "compat").unwrap();
        fs::write(compat_wine.join("steam.exe"), "compat").unwrap();
        fs::write(compat_default_pfx.join("steam.exe"), "compat").unwrap();

        let mut entries = Vec::new();
        search_dir_recursive(&root, &root, true, "steam.exe", 0, &mut entries).unwrap();

        assert_eq!(entries.len(), 1);
        assert!(entries[0].path.ends_with("Steam/steam.exe"));
        let _ = fs::remove_dir_all(root);
    }

    #[test]
    fn recursive_search_does_not_prune_generic_files_lib_wine_project() {
        let root = std::env::temp_dir().join(format!(
            "astrea-search-generic-wine-test-{}",
            std::process::id()
        ));
        let generic_wine = root.join("project/files/lib/wine");
        let _ = fs::remove_dir_all(&root);
        fs::create_dir_all(&generic_wine).unwrap();
        fs::write(generic_wine.join("steam.exe"), "source").unwrap();

        let mut entries = Vec::new();
        search_dir_recursive(&root, &root, true, "steam.exe", 0, &mut entries).unwrap();

        assert_eq!(entries.len(), 1);
        assert!(
            entries[0]
                .path
                .ends_with("project/files/lib/wine/steam.exe")
        );
        let _ = fs::remove_dir_all(root);
    }

    #[test]
    fn recursive_search_does_not_prune_proton_named_non_runtime_project() {
        let root = std::env::temp_dir().join(format!(
            "astrea-search-protonmail-project-test-{}",
            std::process::id()
        ));
        let project_wine = root.join("protonmail-tool/files/lib/wine");
        let project_pfx = root.join("protonmail-tool/files/share/default_pfx");
        let _ = fs::remove_dir_all(&root);
        fs::create_dir_all(&project_wine).unwrap();
        fs::create_dir_all(&project_pfx).unwrap();
        fs::write(project_wine.join("steam.exe"), "source").unwrap();
        fs::write(project_pfx.join("steam-helper.exe"), "source").unwrap();

        let mut entries = Vec::new();
        search_dir_recursive(&root, &root, true, "steam", 0, &mut entries).unwrap();

        assert_eq!(entries.len(), 2);
        assert!(entries.iter().any(|entry| {
            entry
                .path
                .ends_with("protonmail-tool/files/lib/wine/steam.exe")
        }));
        assert!(entries.iter().any(|entry| {
            entry
                .path
                .ends_with("protonmail-tool/files/share/default_pfx/steam-helper.exe")
        }));
        let _ = fs::remove_dir_all(root);
    }

    #[test]
    fn recursive_search_allows_explicit_compat_runtime_root() {
        let root = std::env::temp_dir().join(format!(
            "astrea-search-compat-explicit-test-{}",
            std::process::id()
        ));
        let compat_root = root.join("Games/Proton/drive_c/windows");
        let compat_system32 = compat_root.join("system32");
        let _ = fs::remove_dir_all(&root);
        fs::create_dir_all(&compat_system32).unwrap();
        fs::write(compat_system32.join("steam.exe"), "compat").unwrap();

        let mut entries = Vec::new();
        search_dir_recursive(
            &compat_root,
            &compat_root,
            true,
            "steam.exe",
            0,
            &mut entries,
        )
        .unwrap();

        assert_eq!(entries.len(), 1);
        assert!(entries[0].path.ends_with("system32/steam.exe"));
        let _ = fs::remove_dir_all(root);
    }
}
