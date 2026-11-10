//! Startup language preference, fallback and catalog overlay.
use crate::backend_protocol::{Buffer, array, owned, strings, strip_bom};
use crate::backend_utility::{Utility, from_value};
use crate::{ExplorerCoreString, ExplorerCoreStringList};
use serde_json::{Map, Value, json};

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

/// # Safety
/// All string ranges and candidate descriptors are readable during the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_i18n_load(
    settings: ExplorerCoreString,
    directory: ExplorerCoreString,
    candidates: ExplorerCoreStringList,
) -> *mut Utility {
    let run = || -> Option<Utility> {
        // SAFETY: caller provides readable inputs for this call.
        let settings = std::str::from_utf8(unsafe { array(settings.data, settings.len) }?).ok()?;
        let directory =
            std::str::from_utf8(unsafe { array(directory.data, directory.len) }?).ok()?;
        let candidates = unsafe { strings(&candidates) }?;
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
