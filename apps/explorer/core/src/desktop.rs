//! Qt-independent desktop entry discovery and desktop-file ID handling.

use std::collections::HashMap;
use std::fs;
use std::path::{Path, PathBuf};

#[derive(Clone, Default, Debug, PartialEq)]
pub struct DesktopApplication {
    pub id: String,
    pub name: String,
    pub icon: String,
    pub path: String,
    pub exec: String,
    pub kind: String,
    pub mime_types: Vec<String>,
    pub hidden: bool,
    pub no_display: bool,
}

impl DesktopApplication {
    pub fn usable(&self) -> bool {
        self.kind == "Application" && !self.hidden && !self.exec.trim().is_empty()
    }
}

pub fn normalize_id(value: &str) -> String {
    let mut normalized = clean_path(value.trim());
    if normalized.is_empty() || normalized == "." {
        return String::new();
    }
    normalized = normalized.replace('\\', "/");
    while let Some(rest) = normalized.strip_prefix("./") {
        normalized = rest.to_owned();
    }
    if !normalized.ends_with(".desktop") {
        normalized.push_str(".desktop");
    }
    normalized.replace('/', "-")
}

pub fn id_from_path(path: &str, roots: &[String]) -> String {
    let original = Path::new(path);
    if !original.is_file()
        || !original
            .file_name()
            .is_some_and(|name| name.to_string_lossy().ends_with(".desktop"))
    {
        return String::new();
    }
    let absolute_file = absolute_clean(path);
    for root in roots {
        if root.trim().is_empty() {
            continue;
        }
        let absolute_root = absolute_clean(root);
        let Some(relative) = lexical_relative(&absolute_root, &absolute_file) else {
            continue;
        };
        if relative == "." || relative == ".." || relative.starts_with("../") {
            continue;
        }
        return normalize_id(&relative);
    }
    String::new()
}

pub fn read_desktop(path: &str, roots: &[String]) -> DesktopApplication {
    if !Path::new(path).is_file() {
        return DesktopApplication::default();
    }
    let absolute = absolute_clean(path);
    let contents = fs::read(&absolute).unwrap_or_default();
    let text = String::from_utf8_lossy(&contents);
    let values = parse_desktop_ini(text.trim_start_matches('\u{feff}'));
    let get = |key: &str| {
        values
            .get(key)
            .map(IniValue::as_qstring)
            .unwrap_or_default()
    };
    let id = id_from_path(path, roots);
    let mut name = get("Name");
    if name.is_empty() {
        name = id.clone();
    }
    DesktopApplication {
        id,
        name,
        icon: get("Icon"),
        path: absolute,
        exec: get("Exec"),
        kind: get("Type"),
        mime_types: values
            .get("MimeType")
            .map(|value| value.list_value.clone())
            .unwrap_or_default()
            .split(';')
            .filter(|part| !part.is_empty())
            .map(str::to_owned)
            .collect(),
        hidden: values.get("Hidden").is_some_and(IniValue::to_bool),
        no_display: values.get("NoDisplay").is_some_and(IniValue::to_bool),
    }
}

pub fn build_catalog(roots: &[String]) -> Vec<DesktopApplication> {
    let mut catalog = Vec::new();
    for root in roots {
        if root.trim().is_empty() {
            continue;
        }
        let mut files = Vec::new();
        walk_root(Path::new(root), &mut files);
        for file in files {
            let application = read_desktop(&file.to_string_lossy(), std::slice::from_ref(root));
            if application.usable()
                && !application.id.is_empty()
                && !catalog
                    .iter()
                    .any(|entry: &DesktopApplication| entry.id == application.id)
            {
                catalog.push(application);
            }
        }
    }
    catalog
}

pub fn resolve(
    id: &str,
    catalog: &[DesktopApplication],
    default_roots: &[String],
) -> DesktopApplication {
    if Path::new(id).is_file() {
        let absolute = absolute_clean(id);
        if let Some(entry) = catalog.iter().find(|entry| entry.path == absolute) {
            return entry.clone();
        }
        return read_desktop(id, default_roots);
    }
    let normalized = normalize_id(id);
    catalog
        .iter()
        .find(|entry| entry.id == normalized)
        .cloned()
        .unwrap_or_default()
}

fn walk_root(directory: &Path, files: &mut Vec<PathBuf>) {
    let Ok(entries) = fs::read_dir(directory) else {
        return;
    };
    for entry in entries.flatten() {
        let path = entry.path();
        let Some(name) = path.file_name().map(|name| name.to_string_lossy()) else {
            continue;
        };
        if name.starts_with('.') {
            continue;
        }
        let Ok(metadata) = fs::symlink_metadata(&path) else {
            continue;
        };
        if metadata.file_type().is_symlink() {
            if path.is_file() && name.ends_with(".desktop") {
                files.push(path);
            }
        } else if metadata.is_dir() {
            walk_root(&path, files);
        } else if metadata.is_file() && name.ends_with(".desktop") {
            files.push(path);
        }
    }
}

fn absolute_clean(value: &str) -> String {
    let path = Path::new(value);
    let absolute = if path.is_absolute() {
        path.to_path_buf()
    } else {
        std::env::current_dir().unwrap_or_default().join(path)
    };
    clean_path(&absolute.to_string_lossy())
}

fn clean_path(value: &str) -> String {
    let absolute = value.starts_with('/');
    let mut parts: Vec<&str> = Vec::new();
    for part in value.split('/') {
        match part {
            "" | "." => {}
            ".." if parts.last().is_some_and(|last| *last != "..") => {
                parts.pop();
            }
            ".." => parts.push(part),
            _ => parts.push(part),
        }
    }
    let joined = parts.join("/");
    if absolute {
        format!("/{joined}")
    } else if joined.is_empty() {
        ".".to_owned()
    } else {
        joined
    }
}

fn lexical_relative(root: &str, file: &str) -> Option<String> {
    let root_parts: Vec<_> = root.split('/').filter(|part| !part.is_empty()).collect();
    let file_parts: Vec<_> = file.split('/').filter(|part| !part.is_empty()).collect();
    if root_parts.len() > file_parts.len()
        || root_parts.iter().zip(&file_parts).any(|(a, b)| a != b)
    {
        return None;
    }
    Some(file_parts[root_parts.len()..].join("/"))
}

#[derive(Clone, Debug)]
struct IniValue {
    value: String,
    string_list: bool,
    /// Same value decoded per the freedesktop spec, where `;` separates list
    /// items instead of starting a comment (QSettings truncates there).
    list_value: String,
}

impl IniValue {
    fn as_qstring(&self) -> String {
        if self.string_list {
            String::new()
        } else {
            self.value.clone()
        }
    }

    fn to_bool(&self) -> bool {
        if self.string_list {
            return false;
        }
        let value = self.as_qstring();
        !value.is_empty() && !matches!(value.to_ascii_lowercase().as_str(), "0" | "false")
    }
}

fn parse_desktop_ini(text: &str) -> HashMap<String, IniValue> {
    let mut in_group = false;
    let mut values = HashMap::new();
    let mut physical = text.lines();
    while let Some(raw) = physical.next() {
        let mut logical = raw.trim_end_matches('\r').to_owned();
        while logical.ends_with('\\') {
            logical.pop();
            let Some(continuation) = physical.next() else {
                break;
            };
            logical.push_str(continuation.trim_end_matches('\r'));
        }
        let raw = logical;
        let line = raw.trim();
        if line.starts_with('[') && line.ends_with(']') {
            in_group = &line[1..line.len() - 1] == "Desktop Entry";
            continue;
        }
        if !in_group || line.is_empty() || line.starts_with('#') || line.starts_with(';') {
            continue;
        }
        let Some((key, value)) = line.split_once('=') else {
            continue;
        };
        let value = value.trim();
        let (decoded, string_list) = decode_ini_value(value);
        values.insert(
            key.trim().to_owned(),
            IniValue {
                value: decoded,
                string_list,
                // A comma-bearing value is a QSettings string list; MIME types never
                // contain commas, so keep treating it as unreadable like before.
                list_value: if string_list {
                    String::new()
                } else {
                    decode_ini_list_value(value)
                },
            },
        );
    }
    values
}

fn decode_ini_list_value(value: &str) -> String {
    // Lists such as MimeType hold many `;`-separated items; keep all of them.
    // Drop the separators' comment meaning by quoting-free decoding of each part.
    value
        .split(';')
        .map(|part| decode_ini_value(part).0)
        .collect::<Vec<_>>()
        .join(";")
}

fn decode_ini_value(value: &str) -> (String, bool) {
    if value == "@Invalid()" {
        return (String::new(), false);
    }
    if let Some(value) = value.strip_prefix("@@") {
        return (format!("@{value}"), false);
    }
    if let Some(bytes) = value
        .strip_prefix("@ByteArray(")
        .and_then(|value| value.strip_suffix(')'))
    {
        return (bytes.to_owned(), false);
    }
    let (value, string_list) = strip_ini_quotes_and_comment(value);
    let mut chars = value.chars().peekable();
    let mut decoded = String::new();
    while let Some(ch) = chars.next() {
        if ch != '\\' {
            decoded.push(ch);
            continue;
        }
        match chars.next() {
            Some('a') => decoded.push('\u{7}'),
            Some('b') => decoded.push('\u{8}'),
            Some('f') => decoded.push('\u{c}'),
            Some('n') => decoded.push('\n'),
            Some('r') => decoded.push('\r'),
            Some('t') => decoded.push('\t'),
            Some('v') => decoded.push('\u{b}'),
            Some('\\') => decoded.push('\\'),
            Some('"') => decoded.push('"'),
            Some('x') => {
                let mut digits = String::new();
                while digits.len() < 8 && chars.peek().is_some_and(char::is_ascii_hexdigit) {
                    digits.push(chars.next().unwrap());
                }
                if let Ok(codepoint) = u32::from_str_radix(&digits, 16)
                    && let Some(decoded_char) = char::from_u32(codepoint)
                {
                    decoded.push(decoded_char);
                }
            }
            Some('\n') => {}
            Some(_) => {}
            None => {}
        }
    }
    (decoded, string_list)
}

fn strip_ini_quotes_and_comment(input: &str) -> (String, bool) {
    let mut output = String::new();
    let mut quoted_output = Vec::new();
    let mut quoted = false;
    let mut has_comma = false;
    let chars: Vec<char> = input.chars().collect();
    let mut index = 0;
    while index < chars.len() {
        let ch = chars[index];
        index += 1;
        match ch {
            '"' => {
                quoted = !quoted;
                if !quoted {
                    let mut after_space = index;
                    while chars
                        .get(after_space)
                        .is_some_and(|next| next.is_whitespace())
                    {
                        after_space += 1;
                    }
                    if chars.get(after_space) == Some(&'"') {
                        index = after_space;
                    }
                }
            }
            ';' if !quoted => break,
            ',' if !quoted => {
                has_comma = true;
                output.push(ch);
            }
            '\\' => {
                output.push(ch);
                quoted_output.push(quoted);
                if let Some(next) = chars.get(index).copied() {
                    output.push(next);
                    quoted_output.push(quoted);
                    index += 1;
                }
            }
            _ => {
                output.push(ch);
                quoted_output.push(quoted);
            }
        }
    }
    while output.chars().count() > 0
        && output.chars().next_back().is_some_and(char::is_whitespace)
        && !quoted_output.last().copied().unwrap_or(false)
    {
        output.pop();
        quoted_output.pop();
    }
    (output, has_comma)
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::time::{SystemTime, UNIX_EPOCH};

    struct Temp(PathBuf);
    impl Temp {
        fn new() -> Self {
            let id = SystemTime::now()
                .duration_since(UNIX_EPOCH)
                .unwrap()
                .as_nanos();
            let path = std::env::temp_dir().join(format!("explorer-desktop-{id}"));
            fs::create_dir_all(&path).unwrap();
            Self(path)
        }
        fn file(&self, relative: &str, contents: &str) -> PathBuf {
            let path = self.0.join(relative);
            fs::create_dir_all(path.parent().unwrap()).unwrap();
            fs::write(&path, contents).unwrap();
            path
        }
    }
    impl Drop for Temp {
        fn drop(&mut self) {
            let _ = fs::remove_dir_all(&self.0);
        }
    }

    #[test]
    fn ids_clean_paths_before_backslashes_and_keep_boundaries() {
        assert_eq!(normalize_id(" a/../b "), "b.desktop");
        assert_eq!(normalize_id("a\\b"), "a-b.desktop");
        assert_eq!(normalize_id("../../x"), "..-..-x.desktop");
        assert_eq!(clean_path("/a/../../b"), "/../b");
        assert_eq!(normalize_id("."), "");
    }
    #[test]
    fn nested_ids_and_root_boundaries() {
        let temp = Temp::new();
        let root = temp.0.join("apps");
        let file = temp.file(
            "apps/vendor/tool.desktop",
            "[Desktop Entry]\nType=Application\nExec=tool\n",
        );
        assert_eq!(
            id_from_path(
                file.to_str().unwrap(),
                &[root.to_string_lossy().into_owned()]
            ),
            "vendor-tool.desktop"
        );
        assert_eq!(
            id_from_path(
                file.to_str().unwrap(),
                &[temp.0.join("app").to_string_lossy().into_owned()]
            ),
            ""
        );
    }
    #[test]
    fn first_usable_duplicate_wins_and_unusable_does_not_mask() {
        let temp = Temp::new();
        temp.file(
            "user/foo.desktop",
            "[Desktop Entry]\nType=Application\nHidden=true\nExec=foo\n",
        );
        temp.file(
            "system/foo.desktop",
            "[Desktop Entry]\nType=Application\nExec=systemfoo\n",
        );
        temp.file(
            "system/bar.desktop",
            "[Desktop Entry]\nType=Application\nExec=bar\n",
        );
        let roots =
            [temp.0.join("user"), temp.0.join("system")].map(|p| p.to_string_lossy().into_owned());
        let catalog = build_catalog(&roots);
        assert_eq!(catalog.len(), 2);
        assert_eq!(
            catalog
                .iter()
                .find(|app| app.id == "foo.desktop")
                .unwrap()
                .exec,
            "systemfoo"
        );
    }
    #[test]
    fn mime_lists_keep_every_semicolon_separated_type() {
        let temp = Temp::new();
        let file = temp.file(
            "player.desktop",
            "[Desktop Entry]\nType=Application\nName=Player\nExec=player %U\nMimeType=application/ogg;audio/aac;video/mp4;video/x-matroska;\n",
        );
        let app = read_desktop(file.to_str().unwrap(), &[]);
        assert_eq!(
            app.mime_types,
            ["application/ogg", "audio/aac", "video/mp4", "video/x-matroska"]
        );
        assert_eq!(decode_ini_list_value("a;b;"), "a;b;");
    }
    #[test]
    fn reads_ini_fields_duplicates_and_resolves_external_file() {
        let temp = Temp::new();
        let file = temp.file("outside.desktop", "\u{feff}[Desktop Entry]\r\nType=Application\r\nName=Old\r\nName=\"A\\sName\"\r\nIcon=app\r\nExec=\"/bin/a\\\"b\"\r\nHidden=false\r\nNoDisplay=1\r\nMimeType=text/plain;;image/png;\r\n");
        let app = read_desktop(file.to_str().unwrap(), &[]);
        assert_eq!(app.name, "AName");
        assert_eq!(app.mime_types, ["text/plain", "image/png"]);
        assert!(app.no_display);
        assert!(!app.hidden);
        assert!(app.usable());
        let found = resolve(file.to_str().unwrap(), &[], &[]);
        assert_eq!(found.path, app.path);
    }
    #[cfg(unix)]
    #[test]
    fn unreadable_existing_file_keeps_desktop_identity() {
        use std::os::unix::fs::PermissionsExt;

        let temp = Temp::new();
        let file = temp.file(
            "test.desktop",
            "[Desktop Entry]\nName=Hidden by permissions\n",
        );
        fs::set_permissions(&file, fs::Permissions::from_mode(0o000)).unwrap();
        if fs::read(&file).is_ok() {
            return; // Root and ACL overrides can still read mode-000 files.
        }

        let app = read_desktop(
            file.to_str().unwrap(),
            &[temp.0.to_string_lossy().into_owned()],
        );
        assert_eq!(app.path, absolute_clean(file.to_str().unwrap()));
        assert_eq!(app.id, "test.desktop");
        assert_eq!(app.name, "test.desktop");
        assert!(app.exec.is_empty());
    }
    #[test]
    fn ini_values_follow_qsettings_string_conversion() {
        assert_eq!(
            parse_desktop_ini("[Desktop Entry]\nName=one\nName=two\n")["Name"].as_qstring(),
            "two"
        );
        assert_eq!(decode_ini_value("a,b"), ("a,b".to_owned(), true));
        assert_eq!(decode_ini_value("\"a,b\""), ("a,b".to_owned(), false));
        assert_eq!(decode_ini_value("a\\sb"), ("ab".to_owned(), false));
        assert_eq!(decode_ini_value("a\\\"b"), ("a\"b".to_owned(), false));
        assert_eq!(
            decode_ini_value("\"  spaced  \""),
            ("  spaced  ".to_owned(), false)
        );
        assert_eq!(decode_ini_value("value   "), ("value".to_owned(), false));
        assert_eq!(decode_ini_value("a\\nb"), ("a\nb".to_owned(), false));
        assert_eq!(decode_ini_value("a\\x41b"), ("aЛ".to_owned(), false));
        assert_eq!(decode_ini_value("a;b;"), ("a".to_owned(), false));
        assert_eq!(decode_ini_value("\"a;b\""), ("a;b".to_owned(), false));
        assert_eq!(
            decode_ini_value("text/plain;image/png;"),
            ("text/plain".to_owned(), false)
        );
        assert_eq!(decode_ini_value("a#b"), ("a#b".to_owned(), false));
        assert_eq!(
            decode_ini_value("\\a\\b\\f\\r\\v"),
            ("\u{7}\u{8}\u{c}\r\u{b}".to_owned(), false)
        );
        assert_eq!(decode_ini_value("\"a\" \"b\""), ("ab".to_owned(), false));
        assert_eq!(decode_ini_value("\"a\"b"), ("ab".to_owned(), false));
        assert_eq!(decode_ini_value("@Invalid()"), (String::new(), false));
        assert_eq!(decode_ini_value("@@hello"), ("@hello".to_owned(), false));
        assert_eq!(
            decode_ini_value("@ByteArray(hello)"),
            ("hello".to_owned(), false)
        );
        assert!(
            IniValue {
                value: "yes".to_owned(),
                string_list: false,
                list_value: String::new()
            }
            .to_bool()
        );
        assert!(
            !IniValue {
                value: "0".to_owned(),
                string_list: false,
                list_value: String::new()
            }
            .to_bool()
        );
        assert!(
            !IniValue {
                value: String::new(),
                string_list: true,
                list_value: String::new()
            }
            .to_bool()
        );
    }
    #[cfg(unix)]
    #[test]
    fn scan_skips_directory_symlinks_but_reads_file_symlinks() {
        use std::os::unix::fs::symlink;
        let temp = Temp::new();
        let outside = temp.file(
            "outside/other.desktop",
            "[Desktop Entry]\nType=Application\nExec=x\n",
        );
        let root = temp.0.join("root");
        fs::create_dir_all(&root).unwrap();
        let external_dir = temp.0.join("outside");
        symlink(&external_dir, root.join("linked-dir")).unwrap();
        symlink(&outside, root.join("linked.desktop")).unwrap();
        let catalog = build_catalog(&[root.to_string_lossy().into_owned()]);
        assert_eq!(catalog.len(), 1);
        assert_eq!(catalog[0].id, "linked.desktop");
    }
}
