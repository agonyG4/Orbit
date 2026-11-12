//! Sidebar favorite composition and persistence decisions, independent of Qt.
use crate::mime_apps::clean_path;
use serde_json::{Map, Value, json};
use std::collections::HashSet;

pub fn read_user_directories(home: &str) -> String {
    let bytes = std::fs::read(std::path::Path::new(home).join(".config/user-dirs.dirs"))
        .unwrap_or_default();
    let text = String::from_utf8_lossy(&bytes);
    text.strip_prefix('\u{feff}').unwrap_or(&text).to_owned()
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(i32)]
pub enum Destination {
    None = 0,
    Favorites = 1,
    Hidden = 2,
}
pub struct Edit {
    pub destination: Destination,
    pub value: Value,
}
impl Edit {
    fn none() -> Self {
        Self {
            destination: Destination::None,
            value: Value::Null,
        }
    }
    fn favorites(items: Vec<Value>) -> Self {
        Self {
            destination: Destination::Favorites,
            value: Value::Array(items),
        }
    }
    fn hidden(paths: Vec<String>) -> Self {
        Self {
            destination: Destination::Hidden,
            value: json!(paths),
        }
    }
}
pub struct Favorites {
    pub defaults: Vec<Value>,
    pub items: Vec<Value>,
    pub hidden: Vec<String>,
    trash: String,
}
pub fn normalize(path: &str) -> String {
    if path.starts_with('/') {
        clean_path(path)
    } else {
        path.to_owned()
    }
}
pub fn parse_array(json: &str) -> Vec<Value> {
    match serde_json::from_str::<Value>(json.strip_prefix('\u{feff}').unwrap_or(json)) {
        Ok(Value::Array(items)) => items,
        _ => Vec::new(),
    }
}
fn field<'a>(item: &'a Value, name: &str) -> &'a str {
    item.get(name).and_then(Value::as_str).unwrap_or_default()
}
fn filename(path: &str) -> &str {
    path.rsplit('/').next().unwrap_or_default()
}
fn user_directory(contents: &str, key: &str, fallback: &str, home: &str) -> String {
    let prefix = format!("{key}=\"");
    for (start, _) in contents.match_indices(&prefix) {
        if start != 0 && contents.as_bytes()[start - 1] != b'\n' {
            continue;
        }
        let rest = &contents[start + prefix.len()..];
        if let Some(end) = rest.find('"')
            && end != 0
            && (rest.len() == end + 1 || rest.as_bytes()[end + 1] == b'\n')
        {
            return clean_path(&rest[..end].replace("$HOME", home));
        }
    }
    format!("{}/{fallback}", home.trim_end_matches('/'))
}
fn trash_path(home: &str, data_home: &str) -> String {
    let data = if data_home.starts_with('/') {
        data_home.to_owned()
    } else {
        format!("{}/.local/share", home.trim_end_matches('/'))
    };
    normalize(&format!("{}/Trash/files", data.trim_end_matches('/')))
}
pub fn can_pin(path: &str, home: &str, data_home: &str) -> bool {
    let path = normalize(path);
    path.starts_with('/') && path != trash_path(home, data_home)
}
impl Favorites {
    pub fn new(
        saved: &str,
        hidden: &str,
        home: &str,
        data_home: &str,
        user_dirs: &str,
        text: &impl Fn(&Value) -> String,
    ) -> Self {
        let candidates = [
            ("DESKTOP", "Desktop", "user-desktop"),
            ("DOCUMENTS", "Documents", "folder-documents"),
            ("DOWNLOAD", "Downloads", "folder-download"),
            ("PICTURES", "Pictures", "folder-pictures"),
            ("MUSIC", "Music", "folder-music"),
            ("VIDEOS", "Videos", "folder-videos"),
            ("PUBLICSHARE", "Public", "folder-publicshare"),
            ("TEMPLATES", "Templates", "folder-templates"),
        ];
        let mut seen = HashSet::new();
        let mut defaults = Vec::new();
        for (index, (key, label, icon)) in candidates.into_iter().enumerate() {
            let path = normalize(&user_directory(
                user_dirs,
                &format!("XDG_{key}_DIR"),
                label,
                home,
            ));
            if path.is_empty() || !seen.insert(path.clone()) {
                continue;
            }
            defaults.push(json!({
                "path": path, "label": label, "icon": icon,
                "id": format!("builtin:{index}"), "builtIn": true
            }));
        }
        let hidden: Vec<_> = parse_array(hidden)
            .iter()
            .filter_map(Value::as_str)
            .map(normalize)
            .collect();
        let hidden_set: HashSet<_> = hidden.iter().map(String::as_str).collect();
        let mut items = Vec::new();
        seen.clear();
        for value in parse_array(saved) {
            let mut item = match value {
                Value::Object(item) => item,
                Value::String(path) => Map::from_iter([("path".to_owned(), Value::String(path))]),
                _ => continue,
            };
            let path = text(item.get("path").unwrap_or(&Value::Null));
            if path.is_empty() {
                continue;
            }
            let path = normalize(&path);
            if seen.contains(&path) {
                continue;
            }
            item.insert("path".to_owned(), json!(path));
            if text(item.get("label").unwrap_or(&Value::Null)).is_empty() {
                item.insert("label".to_owned(), json!(filename(&path)));
            }
            if text(item.get("icon").unwrap_or(&Value::Null)).is_empty() {
                item.insert("icon".to_owned(), json!("inode-directory"));
            }
            let item = if let Some(default) = defaults.iter().find(|v| field(v, "path") == path) {
                if hidden_set.contains(path.as_str()) {
                    continue;
                }
                default.clone()
            } else {
                Value::Object(item)
            };
            seen.insert(path);
            items.push(item);
        }
        for item in &defaults {
            let path = field(item, "path");
            if !hidden_set.contains(path) && seen.insert(path.to_owned()) {
                items.push(item.clone());
            }
        }
        Self {
            defaults,
            items,
            hidden,
            trash: trash_path(home, data_home),
        }
    }

    pub fn default_paths(&self) -> Vec<String> {
        self.defaults
            .iter()
            .map(|v| field(v, "path").to_owned())
            .collect()
    }
    pub fn can_pin(&self, path: &str) -> bool {
        let path = normalize(path);
        path.starts_with('/') && path != self.trash
    }
    pub fn contains(&self, path: &str) -> bool {
        let path = normalize(path);
        self.items.iter().any(|v| field(v, "path") == path)
    }
    pub fn visible(&self, path: &str) -> bool {
        !self.hidden.contains(&normalize(path))
    }
    pub fn pin(&self, path: &str, label: &str, icon: &str) -> Edit {
        let path = normalize(path);
        if !self.can_pin(&path) {
            return Edit::none();
        }
        if self.defaults.iter().any(|v| field(v, "path") == path) {
            return Edit::hidden(
                self.hidden
                    .iter()
                    .filter(|p| **p != path)
                    .cloned()
                    .collect(),
            );
        }
        if self.contains(&path) {
            return Edit::none();
        }
        let mut items = self.items.clone();
        items.push(
            json!({"path":path, "label":if label.is_empty() { filename(&path) } else { label },
            "icon":if icon.is_empty() { "inode-directory" } else { icon }}),
        );
        Edit::favorites(items)
    }
    pub fn remove(&self, path: &str) -> Edit {
        let path = normalize(path);
        if self.defaults.iter().any(|v| field(v, "path") == path) {
            if self.hidden.contains(&path) {
                return Edit::none();
            }
            let mut hidden = self.hidden.clone();
            hidden.push(path);
            return Edit::hidden(hidden);
        }
        Edit::favorites(
            self.items
                .iter()
                .filter(|v| field(v, "path") != path)
                .cloned()
                .collect(),
        )
    }
    pub fn commit(&self, items: Vec<Value>) -> Edit {
        let old: Vec<_> = self
            .items
            .iter()
            .map(|v| normalize(field(v, "path")))
            .collect();
        let new: Vec<_> = items.iter().map(|v| normalize(field(v, "path"))).collect();
        if old == new {
            Edit::none()
        } else {
            Edit::favorites(items)
        }
    }

    /// A drag result is safe to persist only while its source sidebar state is current.
    pub fn drag_snapshot_matches(&self, current: &Self) -> bool {
        self.items == current.items
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn reads_user_directories_as_qt_utf8_and_handles_missing_file() {
        let dir = tempfile::tempdir().unwrap();
        let home = dir.path().to_str().unwrap();
        assert!(read_user_directories(home).is_empty());
        let config = dir.path().join(".config");
        std::fs::create_dir(&config).unwrap();
        std::fs::write(
            config.join("user-dirs.dirs"),
            b"\xef\xbb\xbfXDG_DOWNLOAD_DIR=\"$HOME/\xff\"\n",
        )
        .unwrap();
        assert_eq!(
            read_user_directories(home),
            "XDG_DOWNLOAD_DIR=\"$HOME/\u{fffd}\"\n"
        );
    }
    use serde_json::json;
    fn text(v: &Value) -> String {
        match v {
            Value::String(s) => s.clone(),
            Value::Bool(b) => b.to_string(),
            Value::Number(n) => n.to_string(),
            _ => String::new(),
        }
    }
    fn favorites(saved: &str, hidden: &str, user_dirs: &str) -> Favorites {
        Favorites::new(saved, hidden, "/home/test", "/data", user_dirs, &text)
    }
    #[test]
    fn aliases_keep_first_builtin_identity_and_metadata() {
        let f = favorites(
            "[]",
            "[]",
            "XDG_DESKTOP_DIR=\"$HOME\"\nXDG_DOCUMENTS_DIR=\"$HOME\"\n",
        );
        assert_eq!(f.defaults.len(), 7);
        assert_eq!(f.defaults[0]["id"], "builtin:0");
        assert_eq!(f.defaults[1]["id"], "builtin:2");
        assert_eq!(f.defaults[0]["label"], "Desktop");
        assert_eq!(f.defaults[1]["icon"], "folder-download");
    }
    #[test]
    fn legacy_entries_deduplicate_and_preserve_unknown_metadata_and_relative_paths() {
        let f = favorites(
            r#"["/custom/a/../one",{"path":"/custom/one","label":"ignored"},{"path":"relative/../literal","extra":{"x":[1,true]}},false,{},""]"#,
            "[]",
            "",
        );
        assert_eq!(f.items[0]["path"], "/custom/one");
        assert_eq!(f.items[0]["label"], "one");
        assert_eq!(f.items[1]["path"], "relative/../literal");
        assert_eq!(f.items[1]["extra"], json!({"x":[1,true]}));
        assert_eq!(f.items.len(), 10);
    }
    #[test]
    fn malformed_settings_fall_back_and_builtins_override_persisted_metadata() {
        assert_eq!(favorites("bad", "{}", "").items.len(), 8);
        let f = favorites(
            r#"[{"path":"/home/test/Desktop","label":"fake","extra":1}]"#,
            "[]",
            "",
        );
        assert_eq!(f.items[0]["label"], "Desktop");
        assert!(f.items[0].get("extra").is_none());
    }
    #[test]
    fn pin_restores_hidden_default_without_creating_duplicate_custom_item() {
        let f = favorites(
            "[]",
            r#"["/home/test/Desktop/.","/home/test/Desktop",42]"#,
            "",
        );
        assert!(!f.contains("/home/test/Desktop"));
        let edit = f.pin("/home/test/Desktop", "ignored", "ignored");
        assert_eq!(edit.destination, Destination::Hidden);
        assert_eq!(edit.value, json!([]));
        assert_eq!(f.pin("relative", "", "").destination, Destination::None);
        assert!(!f.can_pin("/data/Trash/./files"));
        assert!(!f.can_pin("trash:///"));
    }
    #[test]
    fn remove_custom_preserves_order_and_hide_default_keeps_saved_items() {
        let f = favorites(r#"["/custom/one","/custom/two"]"#, "[]", "");
        let edit = f.remove("/custom/one");
        assert_eq!(edit.destination, Destination::Favorites);
        assert_eq!(edit.value[0]["path"], "/custom/two");
        let hide = f.remove("/home/test/Desktop/.");
        assert_eq!(hide.destination, Destination::Hidden);
        assert_eq!(hide.value, json!(["/home/test/Desktop"]));
    }
    #[test]
    fn commit_compares_normalized_path_order_and_preserves_exact_payload() {
        let f = favorites("[]", "[]", "");
        let mut items = f.items.clone();
        items[0]["path"] = json!("/home/test/./Desktop");
        items[0]["label"] = json!("metadata alone does not commit");
        assert_eq!(f.commit(items.clone()).destination, Destination::None);
        items.swap(0, 1);
        let edit = f.commit(items.clone());
        assert_eq!(edit.destination, Destination::Favorites);
        assert_eq!(edit.value, Value::Array(items));
    }

    #[test]
    fn drag_snapshot_rejects_settings_updates_that_change_sidebar_items() {
        let original = favorites(r#"["/custom/one","/custom/two"]"#, "[]", "");
        let unchanged = favorites(r#"["/custom/one","/custom/two"]"#, "[]", "");
        let replaced = favorites(r#"["/custom/replaced"]"#, "[]", "");
        assert!(original.drag_snapshot_matches(&unchanged));
        assert!(!original.drag_snapshot_matches(&replaced));
    }
    #[test]
    fn user_dirs_follow_legacy_exact_matching_home_substitution_and_fallback() {
        let f = favorites(
            "[]",
            "[]",
            " XDG_DESKTOP_DIR=\"/wrong\"\nXDG_DESKTOP_DIR=\"$HOME/Desk/../桌面\"\nXDG_DOCUMENTS_DIR=\"\"\n",
        );
        assert_eq!(f.defaults[0]["path"], "/home/test/桌面");
        assert_eq!(f.defaults[1]["path"], "/home/test/Documents");
        assert_eq!(normalize("/a/../../b"), "/../b");
        assert_eq!(normalize("relative/../b"), "relative/../b");
    }
}
