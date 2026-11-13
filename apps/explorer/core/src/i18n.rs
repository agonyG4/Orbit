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
pub type QtCatalogCompare = unsafe extern "C" fn(ExplorerI18nRawName, ExplorerI18nRawName) -> i32;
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
    compare_callback: QtCatalogCompare,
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
    let utf8_locale = qt_local_codec_is_utf8();
    files.retain(|file_name| {
        let raw = file_name.as_bytes();
        let view = ExplorerI18nRawName {
            data: raw.as_ptr(),
            len: raw.len(),
        };
        match raw.get(raw.len().saturating_sub(5)..) {
            Some(extension) if extension.is_ascii() => extension.eq_ignore_ascii_case(b".json"),
            _ if utf8_locale => match stable_unicode_json_suffix(raw) {
                Some(matches) => matches,
                None if safe_unicode_catalog_name(raw) => false,
                None => unsafe { matches_callback(view) },
            },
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
    let names_are_ascii = sort_ascii_catalog_names(&mut views);
    let names_are_safe_unicode =
        !names_are_ascii && utf8_locale && sort_safe_unicode_catalog_names(&mut views);
    if !names_are_ascii && !names_are_safe_unicode {
        // QString::compare(..., CaseInsensitive) is a weak ordering: equivalent
        // values form contiguous runs after sorting. Rust uses Qt's runtime
        // comparison semantics here, then checks adjacent values for ties.
        // Ties must go through Qt's original std::sort from the original input
        // order, since its tie ordering depends on that input and implementation.
        let original = views.clone();
        views.sort_by(|left, right| {
            // SAFETY: views still point into `files`, which remains alive.
            unsafe { compare_callback(*left, *right).cmp(&0) }
        });
        let has_ties = views.windows(2).any(|pair| {
            // SAFETY: views still point into `files`, which remains alive.
            unsafe { compare_callback(pair[0], pair[1]) == 0 }
        });
        if has_ties {
            views = original;
            // SAFETY: every view points into `files`, which remains alive and unchanged.
            unsafe { sort_callback(views.as_mut_ptr(), views.len()) };
        }
    }
    views
        .into_iter()
        .filter_map(|view| {
            let raw = unsafe { std::slice::from_raw_parts(view.data, view.len) };
            // QFile::decodeName uses QString's UTF-8 decoder in UTF-8 locales.
            // Both replace each malformed byte with U+FFFD; QString also
            // consumes one leading UTF-8 signature. Keep Qt for other codecs.
            let decoded = if utf8_locale || raw.is_ascii() {
                decode_utf8_catalog_name(raw)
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

// QDir::match("*.json") is case-insensitive. Its Unicode case folding makes
// long-s (U+017F) equivalent to ASCII s. This mapping is stable across the Qt
// Unicode versions we support; keep every other non-ASCII suffix on Qt's
// callback so changing Unicode tables cannot change the result silently.
fn stable_unicode_json_suffix(raw: &[u8]) -> Option<bool> {
    let raw = raw.strip_prefix(&[0xef, 0xbb, 0xbf]).unwrap_or(raw);
    let text = std::str::from_utf8(raw).ok()?;
    let mut suffix = text.chars().rev().take(5).collect::<Vec<_>>();
    if suffix.len() != 5 {
        return Some(false);
    }
    suffix.reverse();
    for (character, expected) in suffix.into_iter().zip(b".json") {
        let folded = match character {
            'ſ' => b's',
            c if c.is_ascii() => c.to_ascii_lowercase() as u8,
            _ => return None,
        };
        if folded != *expected {
            return Some(false);
        }
    }
    Some(true)
}

pub(crate) fn decode_utf8_catalog_name(raw: &[u8]) -> String {
    let raw = raw.strip_prefix(&[0xef, 0xbb, 0xbf]).unwrap_or(raw);
    let mut decoded = String::with_capacity(raw.len());
    let mut offset = 0;
    while offset < raw.len() {
        let byte = raw[offset];
        if byte < 0x80 {
            decoded.push(char::from(byte));
            offset += 1;
            continue;
        }
        let length = match byte {
            0xc2..=0xdf
                if raw
                    .get(offset + 1)
                    .is_some_and(|next| (0x80..=0xbf).contains(next)) =>
            {
                2
            }
            0xe0 if raw
                .get(offset + 1)
                .is_some_and(|next| (0xa0..=0xbf).contains(next))
                && raw
                    .get(offset + 2)
                    .is_some_and(|next| (0x80..=0xbf).contains(next)) =>
            {
                3
            }
            0xe1..=0xec | 0xee..=0xef
                if raw
                    .get(offset + 1)
                    .is_some_and(|next| (0x80..=0xbf).contains(next))
                    && raw
                        .get(offset + 2)
                        .is_some_and(|next| (0x80..=0xbf).contains(next)) =>
            {
                3
            }
            0xed if raw
                .get(offset + 1)
                .is_some_and(|next| (0x80..=0x9f).contains(next))
                && raw
                    .get(offset + 2)
                    .is_some_and(|next| (0x80..=0xbf).contains(next)) =>
            {
                3
            }
            0xf0 if raw
                .get(offset + 1)
                .is_some_and(|next| (0x90..=0xbf).contains(next))
                && raw
                    .get(offset + 2)
                    .is_some_and(|next| (0x80..=0xbf).contains(next))
                && raw
                    .get(offset + 3)
                    .is_some_and(|next| (0x80..=0xbf).contains(next)) =>
            {
                4
            }
            0xf1..=0xf3
                if raw
                    .get(offset + 1)
                    .is_some_and(|next| (0x80..=0xbf).contains(next))
                    && raw
                        .get(offset + 2)
                        .is_some_and(|next| (0x80..=0xbf).contains(next))
                    && raw
                        .get(offset + 3)
                        .is_some_and(|next| (0x80..=0xbf).contains(next)) =>
            {
                4
            }
            0xf4 if raw
                .get(offset + 1)
                .is_some_and(|next| (0x80..=0x8f).contains(next))
                && raw
                    .get(offset + 2)
                    .is_some_and(|next| (0x80..=0xbf).contains(next))
                && raw
                    .get(offset + 3)
                    .is_some_and(|next| (0x80..=0xbf).contains(next)) =>
            {
                4
            }
            _ => {
                // Qt emits one replacement character per malformed byte.
                decoded.push('\u{fffd}');
                offset += 1;
                continue;
            }
        };
        let scalar = std::str::from_utf8(&raw[offset..offset + length])
            .expect("validated UTF-8 sequence")
            .chars()
            .next()
            .expect("nonempty UTF-8 sequence");
        decoded.push(scalar);
        offset += length;
    }
    decoded
}

/// Decode a raw catalog filename using Qt's UTF-8 local-codec replacement rules.
///
/// This narrow ABI lets the C++ differential test exercise the exact Rust
/// decoder without exposing the helper through the public C++ header.
///
/// # Safety
///
/// If name.len is nonzero, name.data must point to at least name.len readable
/// bytes. If output is non-null and capacity is at least the returned length,
/// it must point to that many writable bytes.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_i18n_decode_utf8_catalog_name(
    name: ExplorerI18nRawName,
    output: *mut u8,
    capacity: usize,
) -> usize {
    let raw = if name.len == 0 {
        &[]
    } else {
        // SAFETY: callers provide a readable pointer to len bytes.
        unsafe { std::slice::from_raw_parts(name.data, name.len) }
    };
    let decoded = decode_utf8_catalog_name(raw);
    let bytes = decoded.as_bytes();
    if !output.is_null() && capacity >= bytes.len() {
        // SAFETY: the caller promises capacity writable bytes and lengths match.
        unsafe { std::ptr::copy_nonoverlapping(bytes.as_ptr(), output, bytes.len()) };
    }
    bytes.len()
}

fn qt_local_codec_is_utf8() -> bool {
    // Qt 6 uses UTF-8 for the local 8-bit codec on Unix, irrespective of
    // LC_CTYPE. QFile adds NFC normalization on Darwin, so retain its decoder
    // there; the other Unix targets use the Rust UTF-8 decoder directly.
    !cfg!(target_os = "macos")
}

fn sort_safe_unicode_catalog_names(names: &mut [ExplorerI18nRawName]) -> bool {
    let mut saw_unicode = false;
    let mut keyed_names = Vec::with_capacity(names.len());
    for name in names.iter() {
        // SAFETY: descriptors point into filenames kept alive by `files`.
        let bytes = unsafe { std::slice::from_raw_parts(name.data, name.len) };
        if !safe_unicode_catalog_name(bytes) {
            return false;
        }
        if !bytes.is_ascii() {
            saw_unicode = true;
        }
        let Some(folded) = unicode_catalog_sort_key(bytes) else {
            return false;
        };
        keyed_names.push((folded, *name));
    }
    if !saw_unicode {
        return false;
    }
    keyed_names.sort_by(|left, right| left.0.cmp(&right.0));
    if keyed_names.windows(2).any(|pair| pair[0].0 == pair[1].0) {
        return false;
    }
    for (name, (_, descriptor)) in names.iter_mut().zip(keyed_names) {
        *name = descriptor;
    }
    true
}

fn safe_unicode_catalog_name(bytes: &[u8]) -> bool {
    let Ok(text) = std::str::from_utf8(bytes) else {
        return false;
    };
    text.chars()
        .all(|character| unicode_catalog_fold(character).is_some())
}

// A deliberately bounded, version-independent subset of QString's simple
// case fold. Latin-1 mappings and the uncased blocks below are stable across
// the Unicode versions supported by Qt and Rust. Multi-character folds and
// all other scripts remain on Qt's comparator so Unicode table drift cannot
// silently change catalog selection.
fn unicode_catalog_fold(character: char) -> Option<u16> {
    let scalar = character as u32;
    let folded = match scalar {
        0x0041..=0x005a => scalar + 0x20,
        0x0000..=0x007f => scalar,
        0x00c0..=0x00d6 | 0x00d8..=0x00de => scalar + 0x20,
        0x0178 => 0x00ff,
        0x3040..=0x309f // Hiragana
        | 0x3400..=0x4dbf
        | 0x4e00..=0x9fff // CJK Unified Ideographs
        | 0xac00..=0xd7af // Hangul syllables
        | 0x00a0..=0x00b4 | 0x00b6..=0x00bf // Latin-1 symbols and uncased letters
        | 0x00d7 // multiplication sign
        | 0x00df..=0x00f6
        | 0x00f7 // division sign
        | 0x00f8..=0x00ff => scalar,
        _ => return None,
    };
    u16::try_from(folded).ok()
}

fn unicode_catalog_sort_key(bytes: &[u8]) -> Option<Vec<u16>> {
    std::str::from_utf8(bytes)
        .ok()?
        .chars()
        .map(unicode_catalog_fold)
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
    compare_callback: QtCatalogCompare,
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
            compare_callback,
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
    fn unicode_json_suffix_fast_path_is_bounded_and_bom_aware() {
        for (name, expected) in [
            ("catalog.jſon", true),
            ("catalog.JſON", true),
            ("catalog.jſox", false),
            ("catalog.ſson", false),
            ("\u{feff}catalog.json", true),
            ("\u{feff}catalog.JſON", true),
        ] {
            assert_eq!(
                stable_unicode_json_suffix(name.as_bytes()),
                Some(expected),
                "{name}"
            );
        }
        assert_eq!(stable_unicode_json_suffix(b"catalog.j\xffon"), None);
        assert_eq!(stable_unicode_json_suffix("catalog.😀son".as_bytes()), None);
        assert_eq!(stable_unicode_json_suffix("catalog.𐐀son".as_bytes()), None);
    }

    #[test]
    fn utf8_catalog_decode_replaces_malformed_sequences_and_consumes_only_leading_bom() {
        let cases: &[(&[u8], &str)] = &[
            (b"", ""),
            (b"plain\0text", "plain\0text"),
            (&[0x80], "�"),
            (&[0xbf], "�"),
            (&[0xc0, 0xaf], "��"),
            (&[0xe2, 0x28, 0xa1], "�(�"),
            (&[0xc2], "�"),
            (&[0xe2, 0x82], "��"),
            (&[0xf0, 0x9f, 0x92], "���"),
            (&[0xf0, 0x90, 0x80], "���"),
            (&[0xed, 0xa0, 0x80], "���"),
            (&[0xf4, 0x90, 0x80, 0x80], "����"),
            (&[b'A', 0xff, b'B', 0xc3, 0xa9], "A�Bé"),
            (&[0xef, 0xbb, 0xbf, b'x'], "x"),
            (&[b'x', 0xef, 0xbb, 0xbf, b'y'], "x\u{feff}y"),
            (&[0xef, 0xbb, 0xbf, 0xef, 0xbb, 0xbf], "\u{feff}"),
        ];
        for (input, expected) in cases {
            assert_eq!(
                decode_utf8_catalog_name(input),
                *expected,
                "input {input:02x?}"
            );
        }
        for byte in 0x80..=0xff {
            assert_eq!(decode_utf8_catalog_name(&[byte]), "�", "byte {byte:02x}");
        }
        for first in 0..=u8::MAX {
            for second in 0..=u8::MAX {
                let decoded = decode_utf8_catalog_name(&[first, second]);
                let expected = if (0xc2..=0xdf).contains(&first) && (0x80..=0xbf).contains(&second)
                {
                    char::from_u32((((first & 0x1f) as u32) << 6) | u32::from(second & 0x3f))
                        .unwrap()
                        .to_string()
                } else {
                    let mut expected = String::new();
                    expected.push(if first < 0x80 {
                        char::from(first)
                    } else {
                        '�'
                    });
                    expected.push(if second < 0x80 {
                        char::from(second)
                    } else {
                        '�'
                    });
                    expected
                };
                assert_eq!(decoded, expected, "pair {first:02x} {second:02x}");
            }
        }
    }

    #[test]
    fn safe_unicode_catalog_names_sort_like_case_insensitive_qt_without_ties() {
        let values = ["猫.json", "b中.json", "en_US.json", "A猫.json", "中.json"];
        let mut views: Vec<_> = values
            .iter()
            .map(|value| ExplorerI18nRawName {
                data: value.as_ptr(),
                len: value.len(),
            })
            .collect();

        assert!(sort_safe_unicode_catalog_names(&mut views));
        let sorted: Vec<_> = views
            .iter()
            .map(|view| unsafe {
                std::str::from_utf8(std::slice::from_raw_parts(view.data, view.len)).unwrap()
            })
            .collect();
        assert_eq!(
            sorted,
            ["A猫.json", "b中.json", "en_US.json", "中.json", "猫.json"]
        );

        let mut reversed: Vec<_> = values
            .iter()
            .rev()
            .map(|value| ExplorerI18nRawName {
                data: value.as_ptr(),
                len: value.len(),
            })
            .collect();
        assert!(sort_safe_unicode_catalog_names(&mut reversed));
        let reversed_sorted: Vec<_> = reversed
            .iter()
            .map(|view| unsafe {
                std::str::from_utf8(std::slice::from_raw_parts(view.data, view.len)).unwrap()
            })
            .collect();
        assert_eq!(reversed_sorted, sorted);
    }

    #[test]
    fn safe_unicode_catalog_names_sort_mixed_uncased_bmp_and_ascii() {
        let values = ["zeta.json", "あ.json", "가.json", "猫.json", "Alpha.json"];
        let mut views: Vec<_> = values
            .iter()
            .map(|value| ExplorerI18nRawName {
                data: value.as_ptr(),
                len: value.len(),
            })
            .collect();

        assert!(sort_safe_unicode_catalog_names(&mut views));
        let sorted: Vec<_> = views
            .iter()
            .map(|view| unsafe {
                std::str::from_utf8(std::slice::from_raw_parts(view.data, view.len)).unwrap()
            })
            .collect();
        assert_eq!(
            sorted,
            ["Alpha.json", "zeta.json", "あ.json", "猫.json", "가.json"]
        );
    }

    #[test]
    fn safe_unicode_catalog_sort_rejects_out_of_subset_case_and_scalar_ordering() {
        for values in [
            ["ſ.json", "猫.json"],
            ["😀.json", "猫.json"],
            ["猫.json", "猫.JSON"],
        ] {
            let mut views: Vec<_> = values
                .iter()
                .map(|value| ExplorerI18nRawName {
                    data: value.as_ptr(),
                    len: value.len(),
                })
                .collect();
            assert!(!sort_safe_unicode_catalog_names(&mut views));
        }
        let invalid_utf8 = [b"bad\xed\xa0\x80.json".as_slice(), "猫.json".as_bytes()];
        let mut views: Vec<_> = invalid_utf8
            .iter()
            .map(|value| ExplorerI18nRawName {
                data: value.as_ptr(),
                len: value.len(),
            })
            .collect();
        assert!(!sort_safe_unicode_catalog_names(&mut views));
    }

    #[test]
    fn safe_unicode_catalog_names_fold_latin_one_and_keep_ties_on_qt_path() {
        let values = ["Österreich.json", "Éclair.json", "Åland.json", "ßeta.json"];
        let mut views: Vec<_> = values
            .iter()
            .map(|value| ExplorerI18nRawName {
                data: value.as_ptr(),
                len: value.len(),
            })
            .collect();
        assert!(sort_safe_unicode_catalog_names(&mut views));
        let sorted: Vec<_> = views
            .iter()
            .map(|view| unsafe {
                std::str::from_utf8(std::slice::from_raw_parts(view.data, view.len)).unwrap()
            })
            .collect();
        assert_eq!(
            sorted,
            ["ßeta.json", "Åland.json", "Éclair.json", "Österreich.json"]
        );

        let values = ["Éclair.json", "éclair.json"];
        let mut views: Vec<_> = values
            .iter()
            .map(|value| ExplorerI18nRawName {
                data: value.as_ptr(),
                len: value.len(),
            })
            .collect();
        assert!(!sort_safe_unicode_catalog_names(&mut views));

        // The micro sign has a Greek case-fold mapping, outside this bounded
        // Latin-1 fold table, so it must retain Qt as the oracle.
        let value = "µ.json";
        let mut views = [ExplorerI18nRawName {
            data: value.as_ptr(),
            len: value.len(),
        }];
        assert!(!sort_safe_unicode_catalog_names(&mut views));
    }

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
