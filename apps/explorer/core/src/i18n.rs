//! Startup language preference, fallback and catalog overlay.
use crate::backend_protocol::{Buffer, array, owned, strings, strip_bom};
use crate::backend_utility::{Utility, from_value};
use crate::{ExplorerCoreString, ExplorerCoreStringList};
use serde_json::{Map, Value, json};
use std::os::unix::ffi::OsStrExt;

#[repr(C)]
#[derive(Clone, Copy)]
pub struct ExplorerI18nRawName {
    pub data: *const u8,
    pub len: usize,
}

pub type QtCatalogSort = unsafe extern "C" fn(*mut ExplorerI18nRawName, usize);
pub type QtCatalogNameMatches = unsafe extern "C" fn(ExplorerI18nRawName) -> bool;
pub type QtCatalogNameDecode = unsafe extern "C" fn(ExplorerI18nRawName, *mut u8, usize) -> usize;

struct CatalogCandidate {
    stem: String,
}

const FALLBACK: &str = "en_US";

fn object(bytes: &[u8]) -> Map<String, Value> {
    match serde_json::from_slice(strip_bom(bytes.trim_ascii())) {
        Ok(Value::Object(object)) => object,
        _ => Map::new(),
    }
}

fn language(settings: &[u8], catalogs: &[&str]) -> String {
    let settings = object(settings);
    let preferred = ["language", "locale", "ui_language", "lang"]
        .into_iter()
        .filter_map(|key| match settings.get(key)? {
            Value::String(value) => Some(value.clone()),
            Value::Bool(value) => Some(value.to_string()),
            Value::Number(value) => Some(value.to_string()),
            _ => None,
        })
        .find(|value| !value.trim().is_empty())
        .map_or_else(|| FALLBACK.into(), |value| value.trim().replace('-', "_"));
    catalogs
        .iter()
        .find(|catalog| catalog.eq_ignore_ascii_case(&preferred))
        .copied()
        .unwrap_or(FALLBACK)
        .into()
}

fn catalogs(language: &str, primary: &[u8], fallback: &[u8]) -> Value {
    let fallback = object(fallback);
    let mut primary = object(primary);
    let mut language = language;
    if primary.is_empty() && language != FALLBACK {
        language = FALLBACK;
        primary = fallback.clone();
    }
    let mut messages = fallback.clone();
    messages.extend(primary.clone());
    json!({"language":language, "strings":primary, "fallback":fallback, "messages":messages})
}

fn load_catalogs(
    settings: &std::path::Path,
    directory: &std::path::Path,
    candidates: &[CatalogCandidate],
) -> Value {
    let settings = std::fs::read(settings).unwrap_or_default();
    let names: Vec<&str> = candidates
        .iter()
        .map(|candidate| candidate.stem.as_str())
        .collect();
    let language = language(&settings, &names);
    let fallback = std::fs::read(directory.join("en_US.json")).unwrap_or_default();
    let primary = if language == FALLBACK {
        &fallback
    } else {
        return catalogs(
            &language,
            &std::fs::read(directory.join(format!("{language}.json"))).unwrap_or_default(),
            &fallback,
        );
    };
    catalogs(&language, primary, &fallback)
}

fn discover_catalog_names(
    directory: &std::path::Path,
    sort_callback: QtCatalogSort,
    matches_callback: QtCatalogNameMatches,
    decode_callback: QtCatalogNameDecode,
) -> Vec<CatalogCandidate> {
    let Ok(entries) = std::fs::read_dir(directory) else {
        return Vec::new();
    };
    let mut files = Vec::new();
    for entry in entries.flatten() {
        let file_name = entry.file_name();
        let raw = file_name.as_bytes();
        if raw.starts_with(b".") || !entry.path().is_file() {
            continue;
        }
        files.push(file_name);
    }
    files.retain(|file_name| {
        let raw = file_name.as_bytes();
        let view = ExplorerI18nRawName {
            data: raw.as_ptr(),
            len: raw.len(),
        };
        match raw.get(raw.len().saturating_sub(5)..) {
            Some(extension) if extension.is_ascii() => extension.eq_ignore_ascii_case(b".json"),
            // Qt's Unicode case folding has special equivalences (for example long s)
            // that ASCII-only Rust comparison cannot safely reproduce.
            _ => unsafe { matches_callback(view) },
        }
    });
    let mut views: Vec<_> = files
        .iter()
        .map(|name| {
            let bytes = name.as_bytes();
            ExplorerI18nRawName {
                data: bytes.as_ptr(),
                len: bytes.len(),
            }
        })
        .collect();
    if !sort_ascii_catalog_names(&mut views) {
        // SAFETY: every view points into `files`, which remains alive and unchanged.
        // Keep the Qt comparator for Unicode, lossy-decoded, and case-fold ties.
        unsafe { sort_callback(views.as_mut_ptr(), views.len()) };
    }
    views
        .into_iter()
        .filter_map(|view| {
            // ASCII bytes decode identically through QFile::decodeName for every
            // supported local codec. Keep Qt as the oracle for all other bytes,
            // including UTF-8, BOMs, and malformed sequences whose meaning depends
            // on Qt's locale codec and replacement behavior.
            let raw = unsafe { std::slice::from_raw_parts(view.data, view.len) };
            let decoded = if raw.is_ascii() {
                String::from_utf8(raw.to_vec()).ok()?
            } else {
                let mut decoded = Vec::new();
                let required = unsafe { decode_callback(view, std::ptr::null_mut(), 0) };
                decoded.resize(required, 0);
                let written = unsafe { decode_callback(view, decoded.as_mut_ptr(), decoded.len()) };
                if written > decoded.len() {
                    return None;
                }
                decoded.truncate(written);
                String::from_utf8(decoded).ok()?
            };
            // QFileInfo::completeBaseName removes the final suffix, preserving earlier
            // dots (and leading dots) in the file name.
            let stem = decoded
                .rsplit_once('.')
                .map_or(decoded.as_str(), |(base, _)| base);
            Some(CatalogCandidate {
                stem: stem.to_owned(),
            })
        })
        .collect()
}

fn sort_ascii_catalog_names(names: &mut [ExplorerI18nRawName]) -> bool {
    let mut folded_names = std::collections::HashSet::with_capacity(names.len());
    for name in names.iter() {
        // SAFETY: each descriptor points into a filename held by `files`; names
        // come from read_dir and are non-empty.
        let bytes = unsafe { std::slice::from_raw_parts(name.data, name.len) };
        if !bytes.is_ascii() {
            return false;
        }
        let folded: Vec<u8> = bytes.iter().map(u8::to_ascii_lowercase).collect();
        if !folded_names.insert(folded) {
            return false;
        }
    }
    names.sort_by(|left, right| {
        // SAFETY: descriptors still point into the unchanged filename storage.
        let left = unsafe { std::slice::from_raw_parts(left.data, left.len) };
        // SAFETY: descriptors still point into the unchanged filename storage.
        let right = unsafe { std::slice::from_raw_parts(right.data, right.len) };
        left.iter()
            .map(u8::to_ascii_lowercase)
            .cmp(right.iter().map(u8::to_ascii_lowercase))
    });
    true
}

/// # Safety
/// The settings and directory string ranges are readable during the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_i18n_load(
    settings: ExplorerCoreString,
    directory: ExplorerCoreString,
    sort_callback: QtCatalogSort,
    matches_callback: QtCatalogNameMatches,
    decode_callback: QtCatalogNameDecode,
) -> *mut Utility {
    let run = || -> Option<Utility> {
        // SAFETY: caller provides readable inputs for this call.
        let settings = std::str::from_utf8(unsafe { array(settings.data, settings.len) }?).ok()?;
        let directory =
            std::str::from_utf8(unsafe { array(directory.data, directory.len) }?).ok()?;
        let candidates = discover_catalog_names(
            std::path::Path::new(directory),
            sort_callback,
            matches_callback,
            decode_callback,
        );
        Some(from_value(load_catalogs(
            std::path::Path::new(settings),
            std::path::Path::new(directory),
            &candidates,
        )))
    };
    std::panic::catch_unwind(run)
        .ok()
        .flatten()
        .map_or(std::ptr::null_mut(), |value| Box::into_raw(Box::new(value)))
}

/// # Safety
/// The argument descriptors and their byte ranges must be readable during the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_i18n_language(
    settings: ExplorerCoreString,
    candidates: ExplorerCoreStringList,
) -> *mut Buffer {
    let settings = unsafe { array(settings.data, settings.len) }.unwrap_or_default();
    let candidates = unsafe { strings(&candidates) }.unwrap_or_default();
    owned(Some(Buffer(language(settings, &candidates).into_bytes())))
}

/// # Safety
/// The argument byte ranges must be readable during the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_i18n_catalogs(
    language: ExplorerCoreString,
    primary: ExplorerCoreString,
    fallback: ExplorerCoreString,
) -> *mut Utility {
    let bytes =
        |value: ExplorerCoreString| unsafe { array(value.data, value.len) }.unwrap_or_default();
    let language = std::str::from_utf8(bytes(language)).unwrap_or(FALLBACK);
    let value = catalogs(language, bytes(primary), bytes(fallback));
    owned(Some(from_value(value)))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn loads_selected_catalog_and_falls_back_when_missing() {
        let root = tempfile::tempdir().unwrap();
        let catalogs_dir = root.path().join("catalogs");
        std::fs::create_dir(&catalogs_dir).unwrap();
        let settings = root.path().join("settings.json");
        std::fs::write(&settings, br#"{"locale":"pt-br"}"#).unwrap();
        std::fs::write(
            catalogs_dir.join("en_US.json"),
            br#"{"common":"fallback","only":"english"}"#,
        )
        .unwrap();
        std::fs::write(
            catalogs_dir.join("pt_BR.json"),
            br#"{"common":"traduzido"}"#,
        )
        .unwrap();
        let candidates = ["en_US", "pt_BR"].map(|stem| CatalogCandidate { stem: stem.into() });
        let result = load_catalogs(&settings, &catalogs_dir, &candidates);
        assert_eq!(result["language"], "pt_BR");
        assert_eq!(result["messages"]["common"], "traduzido");
        assert_eq!(result["messages"]["only"], "english");
        std::fs::remove_file(catalogs_dir.join("pt_BR.json")).unwrap();
        let candidates = [CatalogCandidate {
            stem: "pt_BR".into(),
        }];
        let result = load_catalogs(&settings, &catalogs_dir, &candidates);
        assert_eq!(result["language"], "en_US");
        assert_eq!(result["strings"]["common"], "fallback");
    }

    #[test]
    fn prefers_the_first_configured_language_and_overlays_catalogs() {
        assert_eq!(
            language(
                br#"{"locale":" pt-br ","lang":"fr_FR"}"#,
                &["fr_FR", "pt_BR"]
            ),
            "pt_BR"
        );
        let merged = catalogs(
            "pt_BR",
            br#"{"a":"traduzido"}"#,
            br#"{"a":"fallback","b":2}"#,
        );
        assert_eq!(merged["messages"]["a"], "traduzido");
        assert_eq!(merged["messages"]["b"], 2);
        assert_eq!(
            catalogs("pt_BR", b"invalid", br#"{"a":1}"#)["language"],
            FALLBACK
        );
    }
}
