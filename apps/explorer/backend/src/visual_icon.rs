//! Icon identity shared by the directory listing and the visual-metadata pass.
//!
//! Both must name a file's icon the same way, so the listing can show the real icon on the first frame
//! and the metadata pass only refines it (custom icons, emblems, access flags).

use std::fs;
use std::path::Path;
use std::time::UNIX_EPOCH;

use gio::prelude::*;

#[derive(Clone, Debug, Default, Eq, PartialEq)]
pub struct NormalizedIcon {
    pub names: Vec<String>,
    pub file_url: Option<String>,
    pub file_version: Option<String>,
}

pub(crate) fn normalize_icon(icon: &gio::Icon, path: &Path) -> NormalizedIcon {
    if let Some(themed) = icon.downcast_ref::<gio::ThemedIcon>() {
        return NormalizedIcon {
            names: normalize_themed_icon(themed),
            ..NormalizedIcon::default()
        };
    }
    if let Some(file_icon) = icon.downcast_ref::<gio::FileIcon>() {
        return normalize_file_icon(file_icon, path);
    }
    if let Some(emblemed) = icon.downcast_ref::<gio::EmblemedIcon>() {
        return normalize_icon(&emblemed.icon(), path);
    }
    NormalizedIcon::default()
}

pub(crate) fn normalize_icon_and_emblems(icon: &gio::Icon, path: &Path) -> (NormalizedIcon, Vec<String>) {
    if let Some(emblemed) = icon.downcast_ref::<gio::EmblemedIcon>() {
        let mut emblems = Vec::new();
        for emblem in emblemed.emblems() {
            let normalized = normalize_icon(&emblem.icon(), path);
            if let Some(name) = normalized.names.first() {
                append_icon_names(&mut emblems, vec![name.clone()]);
            }
        }
        return (normalize_icon(&emblemed.icon(), path), emblems);
    }
    (normalize_icon(icon, path), Vec::new())
}

pub(crate) fn normalize_file_icon(icon: &gio::FileIcon, _path: &Path) -> NormalizedIcon {
    let file = icon.file();
    if !file.is_native() {
        return NormalizedIcon::default();
    }
    let Some(path) = file.path() else {
        return NormalizedIcon::default();
    };
    if !path.is_file() {
        return NormalizedIcon::default();
    }
    let Some(version) = file_version(&path) else {
        return NormalizedIcon::default();
    };
    NormalizedIcon {
        names: Vec::new(),
        file_url: Some(file.uri().to_string()),
        file_version: Some(version),
    }
}

pub(crate) fn normalize_themed_icon(icon: &gio::ThemedIcon) -> Vec<String> {
    icon.names()
        .into_iter()
        .map(|name| name.to_string())
        .filter(|name| !name.trim().is_empty())
        .collect()
}

pub(crate) fn append_icon_names(names: &mut Vec<String>, candidates: Vec<String>) {
    for name in candidates {
        if !names.contains(&name) {
            names.push(name);
        }
    }
}

pub(crate) fn file_version(path: &Path) -> Option<String> {
    let metadata = fs::metadata(path).ok()?;
    let modified = metadata
        .modified()
        .ok()?
        .duration_since(UNIX_EPOCH)
        .ok()?
        .as_nanos();
    Some(format!("{modified}-{}", metadata.len()))
}

/// Icon names the directory listing reports for one entry. They are the names `file_visual_metadata`
/// would produce for the same entry in the common case.
///
/// Regular files resolve from their name alone, with no I/O, the way Nautilus uses the fast content type.
/// Directories, symlinks, empty files and files with no known type go through one GIO icon query, which is the
/// same call the metadata pass makes, so XDG special folders and sniffed types match.
pub fn listing_icon_names(path: &Path, is_dir: bool, is_symlink: bool, size: u64) -> Vec<String> {
    // GIO names empty files by their emptiness (application-x-zerosize), which the name alone cannot tell.
    if !is_dir && !is_symlink && size > 0 {
        if let Some(file_name) = path.file_name() {
            // GIO flags every name-only guess as uncertain, so the uncertainty flag is not used here. Only the
            // generic octet-stream type needs the sniffing query that the metadata pass would run.
            let (content_type, _uncertain) =
                gio::content_type_guess(Some(Path::new(file_name)), None::<&[u8]>);
            if content_type != "application/octet-stream" {
                let icon = gio::content_type_get_icon(&content_type);
                return normalize_icon_and_emblems(&icon, path).0.names;
            }
        }
    }
    query_icon_names(path)
}

fn query_icon_names(path: &Path) -> Vec<String> {
    let file = gio::File::for_path(path);
    let info = file
        .query_info(
            "standard::icon",
            gio::FileQueryInfoFlags::NONE,
            None::<&gio::Cancellable>,
        )
        .or_else(|_| {
            file.query_info(
                "standard::icon",
                gio::FileQueryInfoFlags::NOFOLLOW_SYMLINKS,
                None::<&gio::Cancellable>,
            )
        });
    let Ok(info) = info else {
        return Vec::new();
    };
    info.icon()
        .map(|icon| normalize_icon_and_emblems(&icon, path).0.names)
        .unwrap_or_default()
}

