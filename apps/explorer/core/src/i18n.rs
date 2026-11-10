//! Startup language preference, fallback and catalog overlay.
use crate::backend_protocol::{Buffer, array, owned, strings, strip_bom};
use crate::backend_utility::{Utility, from_value};
use crate::{ExplorerCoreString, ExplorerCoreStringList};
use serde_json::{Map, Value, json};
use std::cmp::Ordering;
use std::ffi::c_int;

pub type QtCatalogNames = unsafe extern "C" fn(ExplorerCoreString) -> ExplorerCoreStringList;
pub type QtCatalogNameMatches = unsafe extern "C" fn(ExplorerCoreString) -> bool;
pub type QtCatalogNameCompare =
    unsafe extern "C" fn(ExplorerCoreString, ExplorerCoreString) -> c_int;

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
    candidates: &[&str],
) -> Value {
    let settings = std::fs::read(settings).unwrap_or_default();
    let language = language(&settings, candidates);
    let fallback = std::fs::read(directory.join("en_US.json")).unwrap_or_default();
    let primary = if language == FALLBACK {
        &fallback
    } else {
        // Candidate names originate from file names in the catalog directory.
        // Preserve QDir's lexical joining behavior, including unusual names.
        return catalogs(
            &language,
            &std::fs::read(directory.join(format!("{language}.json"))).unwrap_or_default(),
            &fallback,
        );
    };
    catalogs(&language, primary, &fallback)
}

fn qt_catalog_names(directory: &str, callback: QtCatalogNames) -> Vec<String> {
    let directory = ExplorerCoreString {
        data: directory.as_ptr(),
        len: directory.len(),
    };
    // SAFETY: the callback returns a thread-local view valid until this call returns.
    let names = unsafe { callback(directory) };
    // SAFETY: the callback's descriptors and bytes remain readable for this call.
    unsafe { strings(&names) }
        .unwrap_or_default()
        .into_iter()
        .map(str::to_owned)
        .collect()
}

fn discover_catalog_names(
    directory: &std::path::Path,
    names_callback: QtCatalogNames,
    matches_callback: QtCatalogNameMatches,
    compare_callback: QtCatalogNameCompare,
) -> Vec<String> {
    let Some(directory_text) = directory.to_str() else {
        return Vec::new();
    };
    let mut names = Vec::new();
    let Ok(entries) = std::fs::read_dir(directory) else {
        return names;
    };
    for entry in entries.flatten() {
        let name = entry.file_name();
        let Some(name) = name.to_str() else {
            return qt_catalog_names(directory_text, names_callback);
        };
        // QDir::Files includes file symlinks and excludes directories and hidden names.
        if name.starts_with('.') || !entry.path().is_file() {
            continue;
        }
        let view = ExplorerCoreString {
            data: name.as_ptr(),
            len: name.len(),
        };
        // SAFETY: the UTF-8 filename remains alive for the callback.
        if unsafe { matches_callback(view) } {
            names.push(name.to_owned());
        }
    }
    names.sort_by(|left, right| {
        let left = ExplorerCoreString {
            data: left.as_ptr(),
            len: left.len(),
        };
        let right = ExplorerCoreString {
            data: right.as_ptr(),
            len: right.len(),
        };
        // SAFETY: both UTF-8 strings remain alive for the callback.
        match unsafe { compare_callback(left, right) } {
            value if value < 0 => Ordering::Less,
            value if value > 0 => Ordering::Greater,
            _ => Ordering::Equal,
        }
    });
    if names.windows(2).any(|pair| {
        if pair[0].eq_ignore_ascii_case(&pair[1]) {
            return true;
        }
        let left = ExplorerCoreString {
            data: pair[0].as_ptr(),
            len: pair[0].len(),
        };
        let right = ExplorerCoreString {
            data: pair[1].as_ptr(),
            len: pair[1].len(),
        };
        // SAFETY: both strings remain alive for the callback.
        unsafe { compare_callback(left, right) == 0 }
    }) {
        return qt_catalog_names(directory_text, names_callback);
    }
    names
        .into_iter()
        .map(|name| {
            std::path::Path::new(&name)
                .file_stem()
                .unwrap_or_default()
                .to_string_lossy()
                .into_owned()
        })
        .collect()
}

/// # Safety
/// The settings and directory string ranges are readable during the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_i18n_load(
    settings: ExplorerCoreString,
    directory: ExplorerCoreString,
    names_callback: QtCatalogNames,
    matches_callback: QtCatalogNameMatches,
    compare_callback: QtCatalogNameCompare,
) -> *mut Utility {
    let run = || -> Option<Utility> {
        // SAFETY: caller provides readable inputs for this call.
        let settings = std::str::from_utf8(unsafe { array(settings.data, settings.len) }?).ok()?;
        let directory =
            std::str::from_utf8(unsafe { array(directory.data, directory.len) }?).ok()?;
        let candidates = discover_catalog_names(
            std::path::Path::new(directory),
            names_callback,
            matches_callback,
            compare_callback,
        );
        let candidates: Vec<&str> = candidates.iter().map(String::as_str).collect();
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
        let result = load_catalogs(&settings, &catalogs_dir, &["en_US", "pt_BR"]);
        assert_eq!(result["language"], "pt_BR");
        assert_eq!(result["messages"]["common"], "traduzido");
        assert_eq!(result["messages"]["only"], "english");
        std::fs::remove_file(catalogs_dir.join("pt_BR.json")).unwrap();
        let result = load_catalogs(&settings, &catalogs_dir, &["pt_BR"]);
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
