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
