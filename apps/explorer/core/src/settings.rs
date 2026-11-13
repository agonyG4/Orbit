//! Defaults, normalization and change detection for the persisted Qt projection.
use crate::directory_index_ffi::ExplorerDirectoryKey;
use std::collections::HashSet;
use std::ffi::{CStr, c_char};
use std::fs::{self, OpenOptions};
use std::io::Write;
use std::path::Path;

const SHOW_PREVIEW: u32 = 1 << 0;
const PREVIEWS_ENABLED: u32 = 1 << 1;
const SORT_ASCENDING: u32 = 1 << 2;
const SHOW_HIDDEN: u32 = 1 << 3;
const FOLDERS_FIRST: u32 = 1 << 4;
const GROUPING_ENABLED: u32 = 1 << 5;
const CURRENT_PATH: u32 = 1 << 6;
const VIEW_MODE: u32 = 1 << 7;
const SORT_FIELD: u32 = 1 << 8;
const AUTO_MOUNT: u32 = 1 << 9;
const FAVORITES: u32 = 1 << 10;
const HIDDEN_FAVORITES: u32 = 1 << 11;
const ZOOM: u32 = 1 << 12;
const BOOLS: u32 = SHOW_PREVIEW
    | PREVIEWS_ENABLED
    | SORT_ASCENDING
    | SHOW_HIDDEN
    | FOLDERS_FIRST
    | GROUPING_ENABLED;
const DEFAULT_ZOOM: f64 = 1.0;

#[repr(C)]
pub struct SettingsView {
    current_path: ExplorerDirectoryKey,
    view_mode: ExplorerDirectoryKey,
    sort_field: ExplorerDirectoryKey,
    auto_mount: ExplorerDirectoryKey,
    favorites: ExplorerDirectoryKey,
    hidden_favorites: ExplorerDirectoryKey,
    zoom: f64,
    flags: u32,
}

#[repr(C)]
pub struct SettingsChange {
    zoom: f64,
    changed: u32,
}

enum StoredValue {
    Text(Vec<u16>),
    Bool(bool),
    Number(f64),
}

pub struct StoredSettings {
    text: [Vec<u16>; 6],
    flags: u32,
    zoom: f64,
}

const TEXT_KEYS: [&str; 6] = [
    "currentPath",
    "viewMode",
    "sortField",
    "autoMountDeviceIdsJson",
    "sidebarFavoritesJson",
    "sidebarHiddenDefaultFavoritesJson",
];
const BOOL_KEYS: [(&str, u32); 6] = [
    ("showPreview", SHOW_PREVIEW),
    ("previewsEnabled", PREVIEWS_ENABLED),
    ("sortAsc", SORT_ASCENDING),
    ("showHidden", SHOW_HIDDEN),
    ("foldersFirst", FOLDERS_FIRST),
    ("groupingEnabled", GROUPING_ENABLED),
];

fn read_settings(mut read: impl FnMut(&str, u8) -> Option<StoredValue>) -> StoredSettings {
    let defaults = explorer_settings_defaults();
    let mut state = StoredSettings {
        text: [
            defaults.current_path,
            defaults.view_mode,
            defaults.sort_field,
            defaults.auto_mount,
            defaults.favorites,
            defaults.hidden_favorites,
        ]
        .map(|value| unsafe { value.units() }.unwrap_or_default().to_vec()),
        flags: defaults.flags,
        zoom: defaults.zoom,
    };
    for (index, key) in TEXT_KEYS.iter().enumerate() {
        if let Some(StoredValue::Text(value)) = read(key, 0) {
            state.text[index] = value;
        }
    }
    for (key, bit) in BOOL_KEYS {
        if let Some(StoredValue::Bool(value)) = read(key, 1) {
            if value {
                state.flags |= bit;
            } else {
                state.flags &= !bit;
            }
        }
    }
    if let Some(StoredValue::Number(value)) = read("zoomLevel", 2) {
        state.zoom = value;
    }
    state
}

impl StoredSettings {
    fn view(&self) -> SettingsView {
        SettingsView {
            current_path: view(&self.text[0]),
            view_mode: view(&self.text[1]),
            sort_field: view(&self.text[2]),
            auto_mount: view(&self.text[3]),
            favorites: view(&self.text[4]),
            hidden_favorites: view(&self.text[5]),
            zoom: self.zoom,
            flags: self.flags,
        }
    }
}

type ReadSetting = unsafe extern "C" fn(
    *mut std::ffi::c_void,
    *const std::ffi::c_char,
    u8,
    *mut ExplorerDirectoryKey,
    *mut bool,
    *mut f64,
) -> bool;
type WriteSetting = unsafe extern "C" fn(
    *mut std::ffi::c_void,
    *const std::ffi::c_char,
    u8,
    ExplorerDirectoryKey,
    bool,
    f64,
);

/// # Safety
/// The callback and its context remain live during this call. String views must
/// remain readable until the callback is invoked again.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_settings_load(
    context: *mut std::ffi::c_void,
    read: ReadSetting,
) -> *mut StoredSettings {
    std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| {
        let state = read_settings(|key, kind| {
            let key = std::ffi::CString::new(key).ok()?;
            let mut text = view(&[]);
            let mut boolean = false;
            let mut number = 0.0;
            // SAFETY: callback context and output slots are live for the call.
            if !unsafe {
                read(
                    context,
                    key.as_ptr(),
                    kind,
                    &mut text,
                    &mut boolean,
                    &mut number,
                )
            } {
                return None;
            }
            match kind {
                0 => Some(StoredValue::Text(unsafe { text.units() }.ok()?.to_vec())),
                1 => Some(StoredValue::Bool(boolean)),
                2 => Some(StoredValue::Number(number)),
                _ => None,
            }
        });
        Box::into_raw(Box::new(state))
    }))
    .unwrap_or(std::ptr::null_mut())
}

/// Load Explorer's Qt IniFormat settings directly from the supplied file.
/// Missing files produce defaults; malformed or unreadable files also produce
/// defaults, matching QSettings' non-fatal read behavior.
///
/// # Safety
/// `path` is a NUL-terminated UTF-8 path readable for this call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_settings_load_ini(path: *const c_char) -> *mut StoredSettings {
    std::panic::catch_unwind(|| {
        let Some(path) = (unsafe { path_text(path) }) else {
            return std::ptr::null_mut();
        };
        let raw = match fs::read(path) {
            Ok(raw) => raw,
            Err(error) if error.kind() == std::io::ErrorKind::NotFound => Vec::new(),
            Err(_) => return std::ptr::null_mut(),
        };
        if fs::symlink_metadata(path).is_ok_and(|metadata| metadata.file_type().is_symlink()) {
            return std::ptr::null_mut();
        }
        let Ok(contents) = String::from_utf8(raw) else {
            return std::ptr::null_mut();
        };
        if !validate_ini_subset(&contents) {
            return std::ptr::null_mut();
        }
        let values = parse_explorer_values(&contents);
        if values
            .iter()
            .any(|(key, raw)| !explorer_value_supported(key, raw))
        {
            return std::ptr::null_mut();
        }
        let state = read_settings(|key, kind| {
            let raw = values.get(key)?;
            match kind {
                0 => decode_qt_text(raw).map(StoredValue::Text),
                1 => qt_to_bool(raw).map(StoredValue::Bool),
                2 => qt_to_double(raw).map(StoredValue::Number),
                _ => None,
            }
        });
        Box::into_raw(Box::new(state))
    })
    .unwrap_or(std::ptr::null_mut())
}

/// Return whether the existing file uses only the subset reproduced by the
/// Rust INI codec. Callers must use QSettings for unsupported Qt variants.
///
/// # Safety
/// `path` is a NUL-terminated UTF-8 path readable for this call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_settings_ini_compatible(path: *const c_char) -> bool {
    std::panic::catch_unwind(|| {
        let Some(path) = (unsafe { path_text(path) }) else {
            return false;
        };
        if fs::symlink_metadata(path).is_ok_and(|metadata| metadata.file_type().is_symlink()) {
            return false;
        }
        let raw = match fs::read(path) {
            Ok(raw) => raw,
            Err(error) if error.kind() == std::io::ErrorKind::NotFound => return true,
            Err(_) => return false,
        };
        let Ok(contents) = String::from_utf8(raw) else {
            return false;
        };
        if !validate_ini_subset(&contents) {
            return false;
        }
        parse_explorer_values(&contents)
            .iter()
            .all(|(key, value)| explorer_value_supported(key, value))
    })
    .unwrap_or(false)
}

/// Persist Explorer settings while retaining every other INI section/key.
/// The C++ caller holds QLockFile's interoperable lock while this runs;
/// replacement is atomic so concurrent readers see either complete version.
///
/// # Safety
/// `path` is readable UTF-8 and `settings` is a valid view for this call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_settings_save_ini(
    path: *const c_char,
    settings: *const SettingsView,
) -> bool {
    std::panic::catch_unwind(|| {
        let Some(path) = (unsafe { path_text(path) }) else {
            return false;
        };
        if settings.is_null() {
            return false;
        }
        let settings = unsafe { &*settings };
        let raw = match fs::read(path) {
            Ok(raw) => raw,
            Err(error) if error.kind() == std::io::ErrorKind::NotFound => Vec::new(),
            Err(_) => return false,
        };
        if fs::symlink_metadata(path).is_ok_and(|metadata| metadata.file_type().is_symlink()) {
            return false;
        }
        let Ok(contents) = String::from_utf8(raw) else {
            return false;
        };
        if !validate_ini_subset(&contents) {
            return false;
        }
        let Some(values) = settings_to_values(settings) else {
            return false;
        };
        let updated = update_explorer_values(&contents, &values);
        atomic_replace(path, updated.as_bytes()).is_ok()
    })
    .unwrap_or(false)
}

unsafe fn path_text<'a>(path: *const c_char) -> Option<&'a Path> {
    if path.is_null() {
        return None;
    }
    let text = unsafe { CStr::from_ptr(path) }.to_str().ok()?;
    Some(Path::new(text))
}

/// The Rust parser handles a verified UTF-8 Qt INI subset, including an
/// initial BOM and percent-encoded section/key names. Reject structures whose
/// Qt interpretation is not proven, so the caller can use QSettings.
fn validate_ini_subset(text: &str) -> bool {
    if text.contains('\0') {
        return false;
    }
    let mut sections = HashSet::new();
    let mut keys = HashSet::new();
    let mut has_section = false;
    for (line_index, line) in text.split('\n').enumerate() {
        let line = if line_index == 0 {
            line.strip_prefix('\u{feff}').unwrap_or(line)
        } else {
            line
        };
        let line = line.strip_suffix('\r').unwrap_or(line);
        let trimmed = line.trim();
        if trimmed.is_empty() || trimmed.starts_with('#') || trimmed.starts_with(';') {
            continue;
        }
        let trailing_slashes = line
            .chars()
            .rev()
            .take_while(|character| *character == '\\')
            .count();
        if trailing_slashes % 2 == 1 {
            return false;
        }
        if trimmed.starts_with('[') {
            if !trimmed.ends_with(']') || trimmed.len() < 3 {
                return false;
            }
            let raw_name = &trimmed[1..trimmed.len() - 1];
            let Some(name) = decode_ini_name(raw_name) else {
                return false;
            };
            if name.is_empty()
                || !raw_name
                    .bytes()
                    .all(|byte| byte.is_ascii_alphanumeric() || b"_.-%".contains(&byte))
                || !sections.insert(name.to_lowercase())
            {
                return false;
            }
            keys.clear();
            has_section = true;
            continue;
        }
        let Some((key, _)) = trimmed.split_once('=') else {
            return false;
        };
        let raw_key = key.trim();
        let Some(key) = decode_ini_name(raw_key) else {
            return false;
        };
        if !has_section
            || key.is_empty()
            || !raw_key
                .bytes()
                .all(|byte| byte.is_ascii_alphanumeric() || b"_./-%".contains(&byte))
            || !keys.insert(key)
        {
            return false;
        }
    }
    true
}

fn parse_explorer_values(text: &str) -> std::collections::HashMap<String, String> {
    let mut result = std::collections::HashMap::new();
    let mut in_explorer = false;
    for (line_index, line) in text.lines().enumerate() {
        let line = if line_index == 0 {
            line.strip_prefix('\u{feff}').unwrap_or(line)
        } else {
            line
        };
        let line = line.trim();
        if line.starts_with('#') || line.starts_with(';') || line.is_empty() {
            continue;
        }
        if line.starts_with('[') && line.ends_with(']') {
            in_explorer =
                decode_ini_name(line[1..line.len() - 1].trim()).as_deref() == Some("Explorer");
            continue;
        }
        if !in_explorer {
            continue;
        }
        let Some((key, value)) = line.split_once('=') else {
            continue;
        };
        let key = decode_ini_name(key.trim()).unwrap_or_else(|| key.trim().to_owned());
        if TEXT_KEYS.contains(&key.as_str())
            || BOOL_KEYS.iter().any(|(name, _)| *name == key)
            || key == "zoomLevel"
        {
            result.insert(key, value.trim().to_owned());
        }
    }
    result
}

fn explorer_value_supported(key: &str, raw: &str) -> bool {
    if TEXT_KEYS.contains(&key) {
        decode_qt_text(raw).is_some()
    } else if BOOL_KEYS.iter().any(|(name, _)| *name == key) {
        qt_to_bool(raw).is_some()
    } else if key == "zoomLevel" {
        qt_to_double(raw).is_some()
    } else {
        false
    }
}

/// QSettings' IniFormat percent-escapes UTF-8 bytes and UTF-16 code units in
/// section and key names. Reject malformed UTF-8, escapes, and unpaired
/// surrogates so unsupported names continue through QSettings.
fn decode_ini_name(value: &str) -> Option<String> {
    if !value.contains('%') {
        return Some(value.to_owned());
    }
    let bytes = value.as_bytes();
    let mut decoded = Vec::with_capacity(bytes.len());
    let mut utf8 = Vec::with_capacity(bytes.len());
    let mut i = 0;
    while i < bytes.len() {
        if bytes[i] == b'%' {
            if bytes.get(i + 1) == Some(&b'U') {
                let text = std::str::from_utf8(&utf8).ok()?;
                decoded.extend(text.encode_utf16());
                utf8.clear();
                let unit = parse_qt_unicode_unit(bytes.get(i + 2..i + 6)?)?;
                decoded.push(unit);
                i += 6;
                continue;
            }
            let hi = *bytes.get(i + 1)?;
            let lo = *bytes.get(i + 2)?;
            utf8.push((hex_digit(hi)? << 4) | hex_digit(lo)?);
            i += 3;
        } else {
            utf8.push(bytes[i]);
            i += 1;
        }
    }
    decoded.extend(std::str::from_utf8(&utf8).ok()?.encode_utf16());
    String::from_utf16(&decoded).ok()
}

fn hex_digit(value: u8) -> Option<u8> {
    match value {
        b'0'..=b'9' => Some(value - b'0'),
        b'a'..=b'f' => Some(value - b'a' + 10),
        b'A'..=b'F' => Some(value - b'A' + 10),
        _ => None,
    }
}

fn parse_qt_unicode_unit(bytes: &[u8]) -> Option<u16> {
    if bytes.len() != 4 {
        return None;
    }
    let mut unit = 0u16;
    for byte in bytes {
        unit = (unit << 4) | u16::from(hex_digit(*byte)?);
    }
    Some(unit)
}

fn decode_qt_text(raw: &str) -> Option<Vec<u16>> {
    if let Some(value) = decode_qt_variant_value(raw)? {
        return value.to_qt_text();
    }
    decode_qt_ini_text(raw)
}

#[cfg(test)]
fn decode_qt_string(raw: &str) -> Option<String> {
    String::from_utf16(&decode_qt_text(raw)?).ok()
}

fn decode_qt_ini_text(raw: &str) -> Option<Vec<u16>> {
    let mut raw = raw.trim();
    let variant_raw = raw
        .strip_prefix('"')
        .and_then(|value| value.strip_suffix('"'))
        .unwrap_or(raw);
    if variant_raw.starts_with("@Variant(") {
        return decode_qt_variant_value(raw)?.and_then(|value| value.to_qt_text());
    }
    if let Some(value) = variant_raw
        .strip_prefix("@String(")
        .and_then(|v| v.strip_suffix(')'))
    {
        // QSettings uses this wrapper for QString values containing NUL.
        // Its contents are a scalar even when they contain INI separators.
        if !raw.starts_with('"') && value.contains([';', ',', '=']) {
            return None;
        }
        let prefix = if value.starts_with('@') { "@" } else { "" };
        return decode_qt_ini_text(&format!("\"{prefix}{value}\""));
    }
    let mut list = false;
    if let Some(value) = raw
        .strip_prefix("@StringList(")
        .and_then(|value| value.strip_suffix(')'))
    {
        // Qt interprets a non-empty @StringList(...) as QStringList. An empty
        // marker is an ordinary QString, so leave it to the scalar parser.
        if !qt_list_has_separator(value) {
            return None;
        }
        raw = value;
        list = true;
    } else if let Some(value) = raw
        .strip_prefix("@ByteArray(")
        .and_then(|value| value.strip_suffix(')'))
    {
        return decode_qt_byte_array(value).map(|value| {
            crate::i18n::decode_utf8_catalog_name(&value)
                .encode_utf16()
                .collect()
        });
    }
    let mut quoted = false;
    let mut escaped = false;
    let mut quote_count = 0;
    for (index, byte) in raw.bytes().enumerate() {
        if escaped {
            escaped = false;
        } else if byte == b'\\' {
            escaped = true;
        } else if byte == b'"' {
            quoted = !quoted;
            quote_count += 1;
        } else if !quoted && byte == b';' {
            raw = raw[..index].trim_end();
            break;
        } else if !quoted && byte == b',' {
            list = true;
        }
    }
    if quoted || escaped {
        return None;
    }
    if list {
        // Validate each element using the same codec as scalar values.
        // QVariant converts a QStringList to an empty string, false or zero.
        let mut in_quotes = false;
        let mut escaped = false;
        let mut start = 0;
        for (index, byte) in raw.bytes().enumerate().chain([(raw.len(), b',')]) {
            if escaped {
                escaped = false;
            } else if byte == b'\\' {
                escaped = true;
            } else if byte == b'"' {
                in_quotes = !in_quotes;
            } else if byte == b',' && !in_quotes {
                decode_qt_text(&raw[start..index])?;
                start = index + 1;
            }
        }
        return Some(Vec::new());
    }
    let quoted = raw.starts_with('"');
    if quote_count != if quoted { 2 } else { 0 } {
        return None;
    }
    let raw = if quoted {
        if !raw.ends_with('"') || raw.len() < 2 {
            return None;
        }
        &raw[1..raw.len() - 1]
    } else {
        raw
    };
    if raw.starts_with('@') && !raw.starts_with("@@") {
        return None;
    }
    let raw = raw.strip_prefix("@@").map_or(raw, |v| {
        let _ = v;
        &raw[1..]
    });
    let mut out = Vec::new();
    let mut chars = raw.chars();
    while let Some(ch) = chars.next() {
        if ch != '\\' {
            let mut encoded = [0; 2];
            out.extend_from_slice(ch.encode_utf16(&mut encoded));
            continue;
        }
        match chars.next()? {
            'a' => out.push(0x07),
            'b' => out.push(0x08),
            'f' => out.push(0x0c),
            'v' => out.push(0x0b),
            's' => {}
            'n' => out.push('\n' as u16),
            'r' => out.push('\r' as u16),
            't' => out.push('\t' as u16),
            '\\' => out.push('\\' as u16),
            '"' => out.push('"' as u16),
            ',' => {}
            'x' => {
                let mut unit = 0u16;
                let mut has_digits = false;
                while let Some(digit) = chars.clone().next().and_then(|ch| ch.to_digit(16)) {
                    chars.next();
                    unit = unit.wrapping_mul(16).wrapping_add(digit as u16);
                    has_digits = true;
                }
                if has_digits {
                    out.push(unit);
                }
            }
            first @ '0'..='7' => {
                let mut value = u16::from(first as u8 - b'0');
                while let Some(next @ '0'..='7') = chars.clone().next() {
                    chars.next();
                    value = value
                        .wrapping_mul(8)
                        .wrapping_add(u16::from(next as u8 - b'0'));
                }
                out.push(value);
            }
            // QSettings discards unrecognized ASCII escapes (both the slash
            // and escaped byte), except `\\?`, which retains the question
            // mark.
            // QSettings scans the UTF-8 buffer byte-by-byte. For an escaped
            // non-ASCII scalar it consumes the leading byte, then UTF-8
            // decoding replaces each remaining continuation byte with U+FFFD.
            '?' => out.push('?' as u16),
            '\'' => out.push('\'' as u16),
            other if other.is_ascii() => {}
            other => out.extend(std::iter::repeat_n(0xfffd, other.len_utf8() - 1)),
        }
    }
    Some(out)
}

/// Decode the QSettings escaped representation without losing the raw bytes
/// needed for QByteArray's boolean and numeric conversions.
fn decode_qt_byte_array(raw: &str) -> Option<Vec<u8>> {
    if raw.contains([';', ',']) {
        return None;
    }
    let bytes = raw.as_bytes();
    let mut decoded = Vec::with_capacity(bytes.len());
    let mut i = 0;
    while i < bytes.len() {
        if bytes[i] != b'\\' {
            if bytes[i] == b'"' {
                return None;
            }
            if !bytes[i].is_ascii() {
                // QSettings decodes the INI as UTF-8 and converts the
                // resulting QString to Latin-1 for the byte array.
                let character = raw[i..].chars().next()?;
                let mut units = [0u16; 2];
                for unit in character.encode_utf16(&mut units) {
                    decoded.push(u8::try_from(*unit).unwrap_or(b'?'));
                }
                i += character.len_utf8();
                continue;
            }
            decoded.push(bytes[i]);
            i += 1;
            continue;
        }
        i += 1;
        let escaped = *bytes.get(i)?;
        i += 1;
        match escaped {
            b'a' => decoded.push(7),
            b'b' => decoded.push(8),
            b'f' => decoded.push(12),
            b'v' => decoded.push(11),
            b's' => {}
            b'n' => decoded.push(b'\n'),
            b'r' => decoded.push(b'\r'),
            b't' => decoded.push(b'\t'),
            b'\\' => decoded.push(b'\\'),
            b'"' => decoded.push(b'"'),
            b',' => {}
            b'?' | b'\'' => decoded.push(escaped),
            b'x' => {
                let start = i;
                let mut value = 0u16;
                while i < bytes.len() {
                    let Some(digit) = hex_digit(bytes[i]) else {
                        break;
                    };
                    value = value.wrapping_mul(16).wrapping_add(u16::from(digit));
                    i += 1;
                }
                if i > start {
                    decoded.push(u8::try_from(value).unwrap_or(b'?'));
                }
            }
            b'0'..=b'7' => {
                let mut value = u16::from(escaped - b'0');
                while i < bytes.len() && matches!(bytes[i], b'0'..=b'7') {
                    value = value
                        .wrapping_mul(8)
                        .wrapping_add(u16::from(bytes[i] - b'0'));
                    i += 1;
                }
                decoded.push(u8::try_from(value).unwrap_or(b'?'));
            }
            other if other.is_ascii() => {}
            _ => {
                // The INI escape parser consumes the first UTF-8 byte and
                // replaces each remaining continuation byte before Latin-1.
                let character = raw[i - 1..].chars().next()?;
                decoded.extend(std::iter::repeat_n(b'?', character.len_utf8() - 1));
                i += character.len_utf8() - 1;
            }
        }
    }
    Some(decoded)
}

fn qt_list_has_separator(value: &str) -> bool {
    let mut quoted = false;
    let mut escaped = false;
    for byte in value.bytes() {
        if escaped {
            escaped = false;
        } else if byte == b'\\' {
            escaped = true;
        } else if byte == b'"' {
            quoted = !quoted;
        } else if byte == b',' && !quoted {
            return true;
        }
    }
    false
}

fn qt_to_bool(raw: &str) -> Option<bool> {
    if let Some(value) = decode_qt_variant_value(raw)? {
        return Some(value.to_qt_bool()?);
    }
    if let Some(value) = raw
        .trim()
        .strip_prefix("@ByteArray(")
        .and_then(|v| v.strip_suffix(')'))
    {
        return QtVariantValue::ByteArray(decode_qt_byte_array(value)?).to_qt_bool();
    }
    QtVariantValue::Utf16(decode_qt_text(raw)?).to_qt_bool()
}

fn qt_to_double(raw: &str) -> Option<f64> {
    if let Some(value) = decode_qt_variant_value(raw)? {
        return Some(value.to_qt_double()?);
    }
    if let Some(value) = raw
        .trim()
        .strip_prefix("@ByteArray(")
        .and_then(|v| v.strip_suffix(')'))
    {
        return QtVariantValue::ByteArray(decode_qt_byte_array(value)?).to_qt_double();
    }
    QtVariantValue::Utf16(decode_qt_text(raw)?).to_qt_double()
}

#[derive(Debug)]
enum QtVariantValue {
    Empty,
    Bool(bool),
    Signed(i64),
    Unsigned(u64),
    Utf16(Vec<u16>),
    StringList(Option<Vec<u16>>),
    ByteArray(Vec<u8>),
    Double(f64),
    Date(String),
    Time(String),
    DateTime(String),
}

impl QtVariantValue {
    fn to_qt_text(&self) -> Option<Vec<u16>> {
        match self {
            Self::Utf16(value) => Some(value.clone()),
            Self::StringList(value) => Some(value.clone().unwrap_or_default()),
            _ => Some(self.to_qt_string()?.encode_utf16().collect()),
        }
    }

    fn to_qt_string(&self) -> Option<String> {
        Some(match self {
            Self::Empty => String::new(),
            Self::Bool(value) => value.to_string(),
            Self::Signed(value) => value.to_string(),
            Self::Unsigned(value) => value.to_string(),
            Self::Utf16(value) => String::from_utf16(value).ok()?,
            Self::StringList(single) => {
                String::from_utf16(single.as_deref().unwrap_or_default()).ok()?
            }
            Self::ByteArray(value) => crate::i18n::decode_utf8_catalog_name(value),
            Self::Double(value) => qt_compatible_double_string(*value)?,
            Self::Date(value) | Self::Time(value) | Self::DateTime(value) => value.clone(),
        })
    }

    fn to_qt_bool(&self) -> Option<bool> {
        match self {
            Self::Empty => Some(false),
            Self::Bool(value) => Some(*value),
            Self::Signed(value) => Some(*value != 0),
            Self::Unsigned(value) => Some(*value != 0),
            Self::Utf16(value) => Some(
                !value.is_empty()
                    && value.as_slice() != [u16::from(b'0')]
                    && !value
                        .iter()
                        .map(|&unit| {
                            if (65..=90).contains(&unit) {
                                unit + 32
                            } else {
                                unit
                            }
                        })
                        .eq("false".encode_utf16()),
            ),
            Self::StringList(_) => Some(false),
            Self::ByteArray(value) => {
                Some(!value.is_empty() && value != b"0" && !value.eq_ignore_ascii_case(b"false"))
            }
            Self::Double(value) => Some(value.abs() >= 0.5),
            Self::Date(_) | Self::Time(_) | Self::DateTime(_) => Some(false),
        }
    }

    fn to_qt_double(&self) -> Option<f64> {
        match self {
            Self::Empty => Some(0.0),
            Self::Bool(value) => Some(if *value { 1.0 } else { 0.0 }),
            Self::Signed(value) => Some(*value as f64),
            Self::Unsigned(value) => Some(*value as f64),
            Self::Utf16(value) => match String::from_utf16(value) {
                Ok(value) if value.contains('\0') => Some(0.0),
                Ok(value) => parse_qt_double(&value),
                Err(_) => Some(0.0),
            },
            Self::StringList(_) => Some(0.0),
            Self::ByteArray(value) => parse_qt_double(std::str::from_utf8(value).ok()?),
            Self::Double(value) => Some(*value),
            Self::Date(_) | Self::Time(_) | Self::DateTime(_) => Some(0.0),
        }
    }
}

fn decode_qt_variant_value(raw: &str) -> Option<Option<QtVariantValue>> {
    let raw = raw.trim();
    let (raw, quoted) = if raw.starts_with('"') && raw.ends_with('"') {
        (raw.get(1..raw.len().checked_sub(1)?)?, true)
    } else {
        (raw, false)
    };
    if !raw.starts_with("@Variant(") {
        return Some(None);
    }
    let value = raw.strip_prefix("@Variant(")?.strip_suffix(')')?;
    if !quoted && value.contains([';', ',', '=']) {
        return None;
    }
    Some(Some(decode_qt_variant(value)?))
}

/// Decode the deliberately small Qt_4_0 QVariant stream subset used by
/// QSettings' @Variant syntax. Null byte arrays, unknown metatypes and
/// malformed payloads stay on the QSettings path.
fn decode_qt_variant(raw: &str) -> Option<QtVariantValue> {
    let bytes = decode_qt_variant_bytes(raw)?;
    let type_id = u32::from_be_bytes(bytes.get(..4)?.try_into().ok()?);
    let payload = bytes.get(4..)?;
    match type_id {
        // QDataStream's invalid QVariant marker uses the null length sentinel.
        // QSettings converts it to an empty string, false, and zero.
        0 if payload == u32::MAX.to_be_bytes() => Some(QtVariantValue::Empty),
        1 if payload.len() == 1 && payload[0] <= 1 => Some(QtVariantValue::Bool(payload[0] != 0)),
        2 if payload.len() == 4 => Some(QtVariantValue::Signed(i32::from_be_bytes(
            payload.try_into().ok()?,
        ) as i64)),
        3 if payload.len() == 4 => Some(QtVariantValue::Unsigned(u32::from_be_bytes(
            payload.try_into().ok()?,
        ) as u64)),
        4 if payload.len() == 8 => Some(QtVariantValue::Signed(i64::from_be_bytes(
            payload.try_into().ok()?,
        ))),
        5 if payload.len() == 8 => Some(QtVariantValue::Unsigned(u64::from_be_bytes(
            payload.try_into().ok()?,
        ))),
        6 if payload.len() == 8 => {
            let value = f64::from_be_bytes(payload.try_into().ok()?);
            Some(QtVariantValue::Double(value))
        }
        10 if payload.len() >= 4 => {
            let length = u32::from_be_bytes(payload[..4].try_into().ok()?) as usize;
            if length == u32::MAX as usize && payload.len() == 4 {
                return Some(QtVariantValue::Empty);
            }
            let expected_payload_len = 4usize.checked_add(length)?;
            if length == u32::MAX as usize
                || length % 2 != 0
                || payload.len() != expected_payload_len
            {
                return None;
            }
            let units = payload[4..]
                .chunks_exact(2)
                .map(|pair| u16::from_be_bytes([pair[0], pair[1]]))
                .collect::<Vec<_>>();
            Some(QtVariantValue::Utf16(units))
        }
        11 if payload.len() >= 4 => {
            // QDataStream writes QStringList as a count followed by that many
            // QString values. Bound the count by the minimum bytes required
            // per item before iterating untrusted stream data.
            let count = u32::from_be_bytes(payload[..4].try_into().ok()?) as usize;
            if count > payload.len().saturating_sub(4) / 4 {
                return None;
            }
            let mut offset = 4usize;
            let mut single = None;
            for _ in 0..count {
                let length = u32::from_be_bytes(
                    payload
                        .get(offset..offset.checked_add(4)?)?
                        .try_into()
                        .ok()?,
                );
                offset = offset.checked_add(4)?;
                if length == u32::MAX {
                    single = Some(Vec::new());
                    continue;
                }
                let length = usize::try_from(length).ok()?;
                if length % 2 != 0 {
                    return None;
                }
                let end = offset.checked_add(length)?;
                let bytes = payload.get(offset..end)?;
                if count == 1 {
                    single = Some(
                        bytes
                            .chunks_exact(2)
                            .map(|pair| u16::from_be_bytes([pair[0], pair[1]]))
                            .collect(),
                    );
                }
                offset = end;
            }
            (offset == payload.len()).then_some(QtVariantValue::StringList(
                (count == 1).then(|| single.unwrap_or_default()),
            ))
        }
        12 if payload.len() >= 4 => {
            // QByteArray uses a byte count followed by raw bytes; preserve
            // the bytes for QVariant conversions and decode text as Qt does.
            let length = u32::from_be_bytes(payload[..4].try_into().ok()?);
            if length == u32::MAX {
                return (payload.len() == 4).then(|| QtVariantValue::ByteArray(Vec::new()));
            }
            let length = usize::try_from(length).ok()?;
            if length > 1_048_576 || payload.len() != 4usize.checked_add(length)? {
                return None;
            }
            let bytes = &payload[4..];
            Some(QtVariantValue::ByteArray(bytes.to_vec()))
        }
        14 if payload.len() == 4 => {
            let julian_day = u32::from_be_bytes(payload.try_into().ok()?);
            // Qt's QVariant-to-string conversion uses ISO dates, which are
            // empty for invalid dates and years outside 1..=9999. Boolean and
            // numeric conversions of QDate are false and zero respectively.
            Some(QtVariantValue::Date(
                qt_date_from_julian_day(julian_day).unwrap_or_default(),
            ))
        }
        15 if payload.len() == 4 => {
            let milliseconds = u32::from_be_bytes(payload.try_into().ok()?);
            if milliseconds == u32::MAX {
                return Some(QtVariantValue::Time(String::new()));
            }
            if milliseconds > 86_399_999 {
                return None;
            }
            Some(QtVariantValue::Time(format!(
                "{:02}:{:02}:{:02}.{:03}",
                milliseconds / 3_600_000,
                (milliseconds / 60_000) % 60,
                (milliseconds / 1_000) % 60,
                milliseconds % 1_000
            )))
        }
        16 if payload.len() == 9 => {
            let julian_day = u32::from_be_bytes(payload[..4].try_into().ok()?);
            let milliseconds = u32::from_be_bytes(payload[4..8].try_into().ok()?);
            let spec = payload[8];
            // Qt normalizes local wall times against the active timezone when
            // it reconstructs QDateTime (for example, a DST gap can advance
            // 02:30 to 03:30). Only the timezone-independent UTC spec is safe
            // to reproduce here; local, invalid and zone/offset specs stay on
            // the QSettings path.
            if spec != 2 || milliseconds > 86_399_999 {
                return None;
            }
            let date = qt_date_from_julian_day(julian_day)?;
            let mut value = format!(
                "{date}T{:02}:{:02}:{:02}.{:03}",
                milliseconds / 3_600_000,
                (milliseconds / 60_000) % 60,
                (milliseconds / 1_000) % 60,
                milliseconds % 1_000
            );
            value.push('Z');
            Some(QtVariantValue::DateTime(value))
        }
        _ => None,
    }
}

fn qt_date_from_julian_day(julian_day: u32) -> Option<String> {
    // Qt_4_0 serializes QDate as a big-endian quint32 Julian day. Restrict
    // conversion to years 1..=9999, where Qt's ISO QVariant string is stable.
    let jd = i64::from(julian_day);
    if !(1_721_426..=5_373_484).contains(&jd) {
        return None;
    }
    let a = jd + 32_044;
    let b = (4 * a + 3) / 146_097;
    let c = a - (146_097 * b) / 4;
    let d = (4 * c + 3) / 1_461;
    let e = c - (1_461 * d) / 4;
    let m = (5 * e + 2) / 153;
    let day = e - (153 * m + 2) / 5 + 1;
    let month = m + 3 - 12 * (m / 10);
    let year = 100 * b + d - 4_800 + m / 10;
    (1..=9_999)
        .contains(&year)
        .then(|| format!("{year:04}-{month:02}-{day:02}"))
}

/// Qt renders finite doubles with the shorter of fixed and scientific forms,
/// padding the signed exponent to at least two digits and preferring fixed on ties.
fn qt_compatible_double_string(value: f64) -> Option<String> {
    if value.is_nan() {
        return Some("nan".to_owned());
    }
    if value.is_infinite() {
        return Some(
            if value.is_sign_negative() {
                "-inf"
            } else {
                "inf"
            }
            .to_owned(),
        );
    }
    if value == 0.0 {
        return Some("0".to_owned());
    }
    let original = value.to_string();
    let (sign, magnitude) = original
        .strip_prefix('-')
        .map_or(("", original.as_str()), |s| ("-", s));
    let decimal = magnitude.find('.').unwrap_or(magnitude.len());
    let digits: String = magnitude.chars().filter(|ch| *ch != '.').collect();
    let first = digits.bytes().position(|digit| digit != b'0')?;
    let last = digits.bytes().rposition(|digit| digit != b'0')?;
    let significant = &digits[first..=last];
    let significand = significant.parse::<u128>().ok()?;
    let decimal_power = decimal as i32 - first as i32 - significant.len() as i32;
    let mut fixed = original.clone();
    // Rust and Qt may choose opposite representations when adjacent shortest
    // decimals round to the same binary value. Resolve exact midpoint ties
    // using Qt's even decimal digit; keep other ambiguities on QSettings.
    let fraction_digits = digits.len() - decimal;
    for increase in [false, true] {
        let mut alternative = digits.as_bytes().to_vec();
        if increase {
            let mut index = last;
            loop {
                if alternative[index] < b'9' {
                    alternative[index] += 1;
                    break;
                }
                alternative[index] = b'0';
                if index == 0 {
                    alternative.insert(0, b'1');
                    break;
                }
                index -= 1;
            }
        } else {
            // The final significant digit is never zero.
            alternative[last] -= 1;
        }
        let candidate = format!(
            "{}e-{fraction_digits}",
            std::str::from_utf8(&alternative).ok()?
        )
        .parse::<f64>()
        .ok()?;
        if candidate == value.abs() {
            if !qt_decimal_midpoint(value, significand, decimal_power, increase) {
                return None;
            }
            if significand % 2 != 0 {
                let mut output = String::from_utf8(alternative).ok()?;
                if fraction_digits != 0 {
                    let split = output.len().checked_sub(fraction_digits)?;
                    output.insert(split, '.');
                    while output.ends_with('0') {
                        output.pop();
                    }
                    if output.ends_with('.') {
                        output.pop();
                    }
                }
                fixed = format!("{sign}{output}");
            }
            break;
        }
    }
    let magnitude = fixed.strip_prefix('-').unwrap_or(&fixed);
    let decimal = magnitude.find('.').unwrap_or(magnitude.len());
    let digits: String = magnitude.chars().filter(|ch| *ch != '.').collect();
    let first = digits.bytes().position(|digit| digit != b'0')?;
    let last = digits.bytes().rposition(|digit| digit != b'0')?;
    let significant = &digits[first..=last];
    let exponent = decimal as i32 - first as i32 - 1;
    let mantissa = if significant.len() == 1 {
        significant.to_owned()
    } else {
        format!("{}.{}", &significant[..1], &significant[1..])
    };
    let scientific = format!(
        "{sign}{mantissa}e{}{:02}",
        if exponent < 0 { '-' } else { '+' },
        exponent.unsigned_abs()
    );
    Some(if scientific.len() < fixed.len() {
        scientific
    } else {
        fixed
    })
}

/// Compare a decimal midpoint to an f64 exactly using odd integer factors.
fn qt_decimal_midpoint(value: f64, significand: u128, power: i32, increase: bool) -> bool {
    let Some(mut odd) = significand.checked_mul(2).and_then(|v| {
        if increase {
            v.checked_add(1)
        } else {
            v.checked_sub(1)
        }
    }) else {
        return false;
    };
    let binary_exponent;
    if power >= 0 {
        let Some(five) = 5u128.checked_pow(power as u32) else {
            return false;
        };
        let Some(product) = odd.checked_mul(five) else {
            return false;
        };
        odd = product;
        binary_exponent = power - 1;
    } else {
        let Some(five) = 5u128.checked_pow(power.unsigned_abs()) else {
            return false;
        };
        if odd % five != 0 {
            return false;
        }
        odd /= five;
        binary_exponent = power - 1;
    }
    let bits = value.abs().to_bits();
    let encoded_exp = ((bits >> 52) & 0x7ff) as i32;
    let mut mantissa = bits & ((1u64 << 52) - 1);
    let mut exponent = if encoded_exp == 0 {
        -1074
    } else {
        mantissa |= 1u64 << 52;
        encoded_exp - 1023 - 52
    };
    let shift = mantissa.trailing_zeros();
    mantissa >>= shift;
    exponent += shift as i32;
    u128::from(mantissa) == odd && exponent == binary_exponent
}

fn decode_qt_variant_bytes(raw: &str) -> Option<Vec<u8>> {
    let mut bytes = Vec::with_capacity(raw.len());
    let mut chars = raw.chars().peekable();
    while let Some(ch) = chars.next() {
        if ch != '\\' {
            if !ch.is_ascii() || ch.is_control() || ch == '"' {
                return None;
            }
            bytes.push(ch as u8);
            continue;
        }
        match chars.next()? {
            first @ '0'..='7' => {
                // QSettings consumes up to three octal digits.
                let mut value = u16::from(first as u8 - b'0');
                let mut count = 1;
                while count < 3 {
                    let Some(next @ '0'..='7') = chars.peek().copied() else {
                        break;
                    };
                    chars.next();
                    value = value
                        .checked_mul(8)?
                        .checked_add(u16::from(next as u8 - b'0'))?;
                    count += 1;
                    if value > u8::MAX as u16 {
                        return None;
                    }
                }
                bytes.push(value as u8);
            }
            'x' => {
                let mut value = 0u16;
                let mut digits = 0;
                while let Some(digit) = chars.peek().and_then(|ch| ch.to_digit(16)) {
                    chars.next();
                    value = value.checked_mul(16)?.checked_add(digit as u16)?;
                    digits += 1;
                    if value > u8::MAX as u16 {
                        return None;
                    }
                }
                if digits == 0 {
                    return None;
                }
                bytes.push(value as u8);
            }
            'a' => bytes.push(7),
            'b' => bytes.push(8),
            'f' => bytes.push(12),
            'n' => bytes.push(b'\n'),
            'r' => bytes.push(b'\r'),
            't' => bytes.push(b'\t'),
            'v' => bytes.push(11),
            '"' => bytes.push(b'"'),
            '\\' => bytes.push(b'\\'),
            '?' => bytes.push(b'?'),
            '\'' => bytes.push(b'\''),
            _ => return None,
        }
    }
    Some(bytes)
}

fn parse_qt_double(value: &str) -> Option<f64> {
    if value.is_empty() {
        return Some(0.0);
    }
    if value != value.trim() || !is_plain_decimal(value) {
        return None;
    }
    let number = value.parse::<f64>().ok()?;
    number.is_finite().then_some(number)
}

fn is_plain_decimal(value: &str) -> bool {
    let bytes = value.as_bytes();
    let mut index = usize::from(matches!(bytes.first(), Some(&b'+') | Some(&b'-')));
    let mut digits = 0;
    while bytes.get(index).is_some_and(|byte| byte.is_ascii_digit()) {
        index += 1;
        digits += 1;
    }
    if bytes.get(index) == Some(&b'.') {
        index += 1;
        while bytes.get(index).is_some_and(|byte| byte.is_ascii_digit()) {
            index += 1;
            digits += 1;
        }
    }
    if digits == 0 {
        return false;
    }
    if bytes
        .get(index)
        .is_some_and(|byte| *byte == b'e' || *byte == b'E')
    {
        index += 1;
        if bytes
            .get(index)
            .is_some_and(|byte| *byte == b'+' || *byte == b'-')
        {
            index += 1;
        }
        let exponent_start = index;
        while bytes.get(index).is_some_and(|byte| byte.is_ascii_digit()) {
            index += 1;
        }
        if exponent_start == index {
            return false;
        }
    }
    index == bytes.len()
}

fn settings_to_values(settings: &SettingsView) -> Option<Vec<(String, String)>> {
    let strings = [
        &settings.current_path,
        &settings.view_mode,
        &settings.sort_field,
        &settings.auto_mount,
        &settings.favorites,
        &settings.hidden_favorites,
    ];
    let mut values = Vec::with_capacity(13);
    for (key, value) in TEXT_KEYS.iter().zip(strings) {
        let units = unsafe { value.units() }.ok()?;
        let normal = String::from_utf16(units).ok().filter(|text| {
            !text.starts_with('\u{feff}')
                && !text.chars().any(|character| {
                    character.is_control()
                        && !matches!(
                            character,
                            '\n' | '\r' | '\t' | '\x07' | '\x08' | '\x0b' | '\x0c'
                        )
                })
        });
        let encoded = match normal {
            Some(text) => encode_qt_string(&text),
            None => encode_qt_utf16_variant(units)?,
        };
        values.push(((*key).to_owned(), encoded));
    }
    for (key, bit) in BOOL_KEYS {
        values.push((
            key.to_owned(),
            if settings.flags & bit != 0 {
                "true"
            } else {
                "false"
            }
            .to_owned(),
        ));
    }
    values.push(("zoomLevel".to_owned(), settings.zoom.to_string()));
    Some(values)
}

fn encode_qt_utf16_variant(value: &[u16]) -> Option<String> {
    use std::fmt::Write;
    let len = u32::try_from(value.len().checked_mul(2)?).ok()?;
    let mut bytes = Vec::with_capacity(value.len().checked_mul(2)?.checked_add(8)?);
    bytes.extend_from_slice(&10u32.to_be_bytes());
    bytes.extend_from_slice(&len.to_be_bytes());
    for unit in value {
        bytes.extend_from_slice(&unit.to_be_bytes());
    }
    let mut out = String::from("@Variant(");
    let mut needs_quotes = false;
    let mut escape_hex = false;
    for byte in bytes {
        if escape_hex && byte.is_ascii_hexdigit() {
            write!(out, "\\x{byte:x}").ok()?;
            continue;
        }
        escape_hex = false;
        match byte {
            0 => {
                out.push_str("\\0");
                escape_hex = true;
            }
            7 => out.push_str("\\a"),
            8 => out.push_str("\\b"),
            12 => out.push_str("\\f"),
            10 => out.push_str("\\n"),
            13 => out.push_str("\\r"),
            9 => out.push_str("\\t"),
            11 => out.push_str("\\v"),
            b'"' => out.push_str("\\\""),
            b'\\' => out.push_str("\\\\"),
            b';' | b',' | b'=' => {
                needs_quotes = true;
                out.push(char::from(byte));
            }
            1..=31 | 127..=255 => {
                write!(out, "\\x{byte:x}").ok()?;
                escape_hex = true;
            }
            _ => out.push(char::from(byte)),
        }
    }
    out.push(')');
    if needs_quotes {
        out.insert(0, '"');
        out.push('"');
    }
    Some(out)
}

fn encode_qt_string(value: &str) -> String {
    let mut out = String::with_capacity(value.len());
    for ch in value.chars() {
        match ch {
            '\x07' => out.push_str("\\a"),
            '\x08' => out.push_str("\\b"),
            '\x0c' => out.push_str("\\f"),
            '\x0b' => out.push_str("\\v"),
            '\\' => out.push_str("\\\\"),
            '"' => out.push_str("\\\""),
            '\n' => out.push_str("\\n"),
            '\r' => out.push_str("\\r"),
            '\t' => out.push_str("\\t"),
            _ => out.push(ch),
        }
    }
    if out.starts_with('@') {
        out.insert(0, '@');
    }
    if out.contains(';')
        || out.contains(',')
        || out.contains('"')
        || out.starts_with(' ')
        || out.ends_with(' ')
    {
        format!("\"{out}\"")
    } else {
        out
    }
}

fn update_explorer_values(text: &str, values: &[(String, String)]) -> String {
    let mut lines: Vec<String> = text.split_inclusive('\n').map(str::to_owned).collect();
    if !text.is_empty() && !text.ends_with('\n') { /* final line is already retained */ }
    let mut section = None;
    let mut explorer_seen = false;
    let mut explorer_end = None;
    let mut found = vec![false; values.len()];
    for index in 0..lines.len() {
        let mut bare = lines[index].trim_end_matches(['\r', '\n']).trim();
        if index == 0 {
            bare = bare.strip_prefix('\u{feff}').unwrap_or(bare);
        }
        if bare.starts_with('[') && bare.ends_with(']') {
            if section == Some(true) {
                explorer_end = Some(index);
            }
            let is_explorer =
                decode_ini_name(bare[1..bare.len() - 1].trim()).as_deref() == Some("Explorer");
            section = Some(is_explorer);
            explorer_seen |= is_explorer;
            continue;
        }
        if section != Some(true) {
            continue;
        }
        let Some((key, _)) = bare.split_once('=') else {
            continue;
        };
        let decoded_key = decode_ini_name(key.trim()).unwrap_or_else(|| key.trim().to_owned());
        if let Some((value_index, (_, value))) = values
            .iter()
            .enumerate()
            .find(|(_, (name, _))| name == &decoded_key)
        {
            let ending = if lines[index].ends_with("\r\n") {
                "\r\n"
            } else if lines[index].ends_with('\n') {
                "\n"
            } else {
                ""
            };
            lines[index] = format!("{}={value}{ending}", key.trim());
            found[value_index] = true;
        }
    }
    let missing = values
        .iter()
        .enumerate()
        .filter(|(i, _)| !found[*i])
        .map(|(_, p)| format!("{}={}\n", p.0, p.1))
        .collect::<String>();
    if !explorer_seen {
        if !lines.is_empty() && !lines.last().is_some_and(|line| line.ends_with('\n')) {
            lines.push("\n".to_owned());
        }
        lines.push("[Explorer]\n".to_owned());
        lines.push(missing);
    } else {
        let insert_at = explorer_end.unwrap_or(lines.len());
        if !missing.is_empty() {
            if insert_at > 0 && !lines[insert_at - 1].ends_with('\n') {
                lines[insert_at - 1].push('\n');
            }
            lines.insert(insert_at, missing);
        }
    }
    lines.concat()
}

fn atomic_replace(path: &Path, contents: &[u8]) -> std::io::Result<()> {
    let parent = path
        .parent()
        .filter(|p| !p.as_os_str().is_empty())
        .unwrap_or(Path::new("."));
    let mut temp = tempfile::NamedTempFile::new_in(parent)?;
    if let Ok(metadata) = fs::metadata(path) {
        temp.as_file().set_permissions(metadata.permissions())?;
    }
    temp.write_all(contents)?;
    temp.as_file().sync_all()?;
    temp.persist(path).map_err(|error| error.error)?;
    if let Ok(directory) = OpenOptions::new().read(true).open(parent) {
        let _ = directory.sync_all();
    }
    Ok(())
}

/// # Safety
/// `state` is live; returned text views borrow it.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_settings_loaded_view(state: &StoredSettings) -> SettingsView {
    state.view()
}

/// # Safety
/// Consume a live state exactly once, or pass null.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_settings_loaded_free(state: *mut StoredSettings) {
    if !state.is_null() {
        drop(unsafe { Box::from_raw(state) });
    }
}

/// # Safety
/// View and nested strings are readable, and the callback must not retain views
/// or unwind; it runs synchronously with the supplied context.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_settings_save(
    settings: *const SettingsView,
    context: *mut std::ffi::c_void,
    write: WriteSetting,
) -> bool {
    std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| {
        if settings.is_null() {
            return false;
        }
        let settings = unsafe { &*settings };
        let strings = [
            &settings.current_path,
            &settings.view_mode,
            &settings.sort_field,
            &settings.auto_mount,
            &settings.favorites,
            &settings.hidden_favorites,
        ];
        let Some(strings) = strings
            .iter()
            .map(|s| unsafe { s.units() }.ok())
            .collect::<Option<Vec<_>>>()
        else {
            return false;
        };
        for (index, key) in TEXT_KEYS.iter().enumerate() {
            let Ok(key) = std::ffi::CString::new(*key) else {
                return false;
            };
            unsafe { write(context, key.as_ptr(), 0, view(strings[index]), false, 0.0) };
        }
        for (key, bit) in BOOL_KEYS {
            let Ok(key) = std::ffi::CString::new(key) else {
                return false;
            };
            unsafe {
                write(
                    context,
                    key.as_ptr(),
                    1,
                    view(&[]),
                    settings.flags & bit != 0,
                    0.0,
                )
            };
        }
        let key = c"zoomLevel";
        unsafe { write(context, key.as_ptr(), 2, view(&[]), false, settings.zoom) };
        true
    }))
    .unwrap_or(false)
}

fn view(units: &[u16]) -> ExplorerDirectoryKey {
    ExplorerDirectoryKey {
        data: units.as_ptr(),
        len: units.len(),
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_settings_defaults() -> SettingsView {
    const LIST: &[u16] = &[108, 105, 115, 116]; // list
    const NAME: &[u16] = &[110, 97, 109, 101]; // name
    const EMPTY_JSON: &[u16] = &[91, 93]; // []
    SettingsView {
        current_path: view(&[]),
        view_mode: view(LIST),
        sort_field: view(NAME),
        auto_mount: view(EMPTY_JSON),
        favorites: view(EMPTY_JSON),
        hidden_favorites: view(EMPTY_JSON),
        zoom: DEFAULT_ZOOM,
        flags: PREVIEWS_ENABLED | SORT_ASCENDING | FOLDERS_FIRST | GROUPING_ENABLED,
    }
}

fn normalize_zoom(value: f64) -> f64 {
    if value.is_nan() {
        DEFAULT_ZOOM
    } else {
        value.clamp(0.75, 2.0)
    }
}

fn close_zoom(old: f64, new: f64) -> bool {
    old.is_finite() && (old - new).abs() * 1.0e12 <= old.abs().min(new.abs())
}

/// # Safety
/// Views and their UTF-16 ranges are readable for the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_settings_compare(
    before: *const SettingsView,
    after: *const SettingsView,
) -> SettingsChange {
    let (before, after) = unsafe { (&*before, &*after) };
    let mut changed = (before.flags ^ after.flags) & BOOLS;
    for (bit, left, right) in [
        (CURRENT_PATH, &before.current_path, &after.current_path),
        (VIEW_MODE, &before.view_mode, &after.view_mode),
        (SORT_FIELD, &before.sort_field, &after.sort_field),
        (AUTO_MOUNT, &before.auto_mount, &after.auto_mount),
        (FAVORITES, &before.favorites, &after.favorites),
        (
            HIDDEN_FAVORITES,
            &before.hidden_favorites,
            &after.hidden_favorites,
        ),
    ] {
        let (left, right) = unsafe { (left.units(), right.units()) };
        if left != right {
            changed |= bit;
        }
    }

    let zoom = normalize_zoom(after.zoom);
    // Never retain an invalid persisted value just because it is close to a bound.
    let zoom = if (0.75..=2.0).contains(&before.zoom) && close_zoom(before.zoom, zoom) {
        before.zoom
    } else {
        changed |= ZOOM;
        zoom
    };
    SettingsChange { zoom, changed }
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_settings_zoom_step(current: f64, operation: u8) -> f64 {
    match operation {
        1 => current + 0.1,
        2 => current - 0.1,
        _ => DEFAULT_ZOOM,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn persisted_settings_keep_defaults_and_read_typed_fields() {
        let result = read_settings(|key, _kind| match key {
            "currentPath" => Some(StoredValue::Text(vec![0xd800, 65])),
            "sortAsc" => Some(StoredValue::Bool(false)),
            "showPreview" => Some(StoredValue::Bool(true)),
            "zoomLevel" => Some(StoredValue::Number(5.0)),
            _ => None,
        });
        assert_eq!(result.text[0], vec![0xd800, 65]);
        assert_eq!(result.text[1], "list".encode_utf16().collect::<Vec<_>>());
        assert_eq!(result.flags & SHOW_PREVIEW, SHOW_PREVIEW);
        assert_eq!(result.flags & SORT_ASCENDING, 0);
        assert_eq!(result.flags & FOLDERS_FIRST, FOLDERS_FIRST);
        assert_eq!(result.zoom, 5.0);
    }

    #[test]
    fn qt_escaped_comma_uses_ini_escape_rules() {
        assert_eq!(decode_qt_string(r#"\,b"#).as_deref(), Some("b"));
        assert_eq!(decode_qt_string(r#"a\,b"#).as_deref(), Some("ab"));
        assert_eq!(decode_qt_string(r#""a\,b",c"#).as_deref(), Some(""));
    }

    #[test]
    fn decimal_midpoint_comparison_handles_scales_and_signs_exactly() {
        assert!(qt_decimal_midpoint(1.25, 12, -1, true));
        assert!(qt_decimal_midpoint(-1.25, 13, -1, false));
        assert!(qt_decimal_midpoint(25.0, 2, 1, true));
        assert!(!qt_decimal_midpoint(1.25, 11, -1, true));
        assert!(!qt_decimal_midpoint(1.25, 12, -200, true));
        assert_eq!(
            qt_compatible_double_string(2181495296738027.25).as_deref(),
            Some("2181495296738027.2")
        );
    }

    #[test]
    fn comparison_reports_only_changed_fields_and_keeps_native_path_identity() {
        let mut before = explorer_settings_defaults();
        let mut after = explorer_settings_defaults();
        before.current_path = view(&[0xd800]);
        after.current_path = view(&[0xd801]);
        after.flags ^= PREVIEWS_ENABLED | SORT_ASCENDING;
        after.zoom += 1e-14;
        let change = unsafe { explorer_settings_compare(&before, &after) };
        assert_eq!(
            change.changed,
            CURRENT_PATH | PREVIEWS_ENABLED | SORT_ASCENDING
        );
        assert_eq!(change.zoom, DEFAULT_ZOOM);
    }

    #[test]
    fn comparison_repairs_invalid_persisted_zoom_and_nan_requests() {
        let mut before = explorer_settings_defaults();
        before.zoom = 9.0;
        let change = unsafe { explorer_settings_compare(&before, &before) };
        assert_eq!(change.changed, ZOOM);
        assert_eq!(change.zoom, 2.0);
        let mut after = explorer_settings_defaults();
        after.zoom = f64::NAN;
        let change = unsafe { explorer_settings_compare(&before, &after) };
        assert_eq!(change.changed, ZOOM);
        assert_eq!(change.zoom, DEFAULT_ZOOM);
    }
}
