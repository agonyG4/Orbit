use crate::desktop::{DesktopApplication, normalize_id};
use std::collections::HashSet;
use std::fs;
use std::path::{Component, Path};

#[derive(Clone, Default, Debug)]
pub struct XdgPaths {
    pub home: String,
    pub config_home: String,
    pub config_dirs: Vec<String>,
    pub data_home: String,
    pub data_dirs: Vec<String>,
    pub state_home: String,
    pub cache_home: String,
    pub current_desktop: String,
}

#[derive(Debug)]
pub struct MimePathSelection {
    explicit: bool,
}

impl MimePathSelection {
    pub fn from_qt_utf16(value: &[u16]) -> Self {
        Self {
            explicit: !crate::archive::qt_trimmed(value).is_empty(),
        }
    }

    pub fn is_explicit(&self) -> bool {
        self.explicit
    }
}

pub(crate) fn clean_path(value: &str) -> String {
    if value.is_empty() {
        return ".".into();
    }
    let path = Path::new(value);
    let mut parts: Vec<String> = Vec::new();
    let absolute = path.is_absolute();
    for component in path.components() {
        match component {
            Component::RootDir | Component::Prefix(_) => {}
            Component::CurDir => {}
            Component::ParentDir => {
                if parts.last().is_some_and(|p| p != "..") {
                    parts.pop();
                } else {
                    parts.push("..".into());
                }
            }
            Component::Normal(part) => parts.push(part.to_string_lossy().into_owned()),
        }
    }
    let joined = parts.join("/");
    if absolute {
        format!("/{}", joined)
    } else if joined.is_empty() {
        ".".into()
    } else {
        joined
    }
}

pub(crate) fn join_path(base: &str, child: &str) -> String {
    if Path::new(child).is_absolute() {
        child.to_owned()
    } else {
        let mut directory = if base.is_empty() { "." } else { base }.to_owned();
        if directory.len() > 1 && directory.ends_with('/') {
            directory.pop();
        }
        if directory.ends_with('/') {
            format!("{directory}{child}")
        } else {
            format!("{directory}/{child}")
        }
    }
}

fn env_value<'a>(environment: &'a [(String, String)], key: &str) -> Option<&'a str> {
    environment
        .iter()
        .rev()
        .find(|(k, _)| k == key)
        .map(|(_, v)| v.as_str())
}

impl XdgPaths {
    pub fn from_environment(environment: &[(String, String)], fallback_home: &str) -> XdgPaths {
        let home = env_value(environment, "HOME").unwrap_or("").trim();
        let home = if home.is_empty() {
            fallback_home.to_owned()
        } else {
            home.to_owned()
        };
        let scalar = |key: &str, fallback: String| {
            let value = env_value(environment, key).unwrap_or("").trim();
            if value.is_empty() {
                fallback
            } else {
                value.to_owned()
            }
        };
        let list = |key: &str, fallback: Vec<String>| {
            let value = env_value(environment, key).unwrap_or("").trim();
            if value.is_empty() {
                fallback
            } else {
                value
                    .split(':')
                    .filter(|part| !part.is_empty())
                    .map(str::to_owned)
                    .collect()
            }
        };
        XdgPaths {
            config_home: scalar("XDG_CONFIG_HOME", join_path(&home, ".config")),
            config_dirs: list("XDG_CONFIG_DIRS", vec!["/etc/xdg".into()]),
            data_home: scalar("XDG_DATA_HOME", join_path(&home, ".local/share")),
            data_dirs: list(
                "XDG_DATA_DIRS",
                vec!["/usr/local/share".into(), "/usr/share".into()],
            ),
            state_home: scalar("XDG_STATE_HOME", join_path(&home, ".local/state")),
            cache_home: scalar("XDG_CACHE_HOME", join_path(&home, ".cache")),
            current_desktop: env_value(environment, "XDG_CURRENT_DESKTOP")
                .unwrap_or("")
                .trim()
                .to_owned(),
            home,
        }
    }

    pub fn application_roots(&self) -> Vec<String> {
        let mut roots = Vec::new();
        let mut seen = HashSet::new();
        for base in std::iter::once(&self.data_home).chain(self.data_dirs.iter()) {
            let path = clean_path(&join_path(base, "applications"));
            if seen.insert(path.clone()) {
                roots.push(path);
            }
        }
        roots
    }

    pub fn desktop_names(&self) -> Vec<String> {
        let mut names = Vec::new();
        for raw in self.current_desktop.split(':') {
            let name = raw.trim().to_lowercase();
            if !name.is_empty() && !names.contains(&name) {
                names.push(name);
            }
        }
        names
    }

    pub fn mime_search_locations(&self) -> Vec<(String, bool)> {
        let names = self.desktop_names();
        let mut result = Vec::new();
        let mut append = |directory: &str| {
            if directory.trim().is_empty() {
                return;
            }
            for name in &names {
                result.push((join_path(directory, &format!("{name}-mimeapps.list")), true));
            }
            result.push((join_path(directory, "mimeapps.list"), false));
        };
        append(&self.config_home);
        for directory in &self.config_dirs {
            append(directory);
        }
        append(&join_path(&self.data_home, "applications"));
        for directory in &self.data_dirs {
            append(&join_path(directory, "applications"));
        }
        result
    }
}

pub fn from_environment(environment: &[(String, String)], fallback_home: &str) -> XdgPaths {
    XdgPaths::from_environment(environment, fallback_home)
}

fn split_lines(contents: &str) -> Vec<String> {
    if contents.is_empty() {
        Vec::new()
    } else {
        contents.split('\n').map(str::to_owned).collect()
    }
}

fn normalize_values(value: &str) -> Vec<String> {
    let mut result = Vec::new();
    for raw in value.split(';').filter(|v| !v.is_empty()) {
        let id = normalize_id(raw);
        if !id.is_empty() && !result.contains(&id) {
            result.push(id);
        }
    }
    result
}

fn section_end(lines: &[String], start: usize) -> usize {
    lines
        .iter()
        .enumerate()
        .skip(start + 1)
        .find_map(|(i, line)| {
            let line = line.trim();
            (line.starts_with('[') && line.ends_with(']')).then_some(i)
        })
        .unwrap_or(lines.len())
}

fn values_for(lines: &[String], section: &str, mime: &str) -> Vec<String> {
    let Some(start) = lines.iter().position(|line| line.trim() == section) else {
        return Vec::new();
    };
    for line in &lines[start + 1..section_end(lines, start)] {
        let line = line.trim();
        if line.is_empty() || line.starts_with('#') || line.starts_with(';') {
            continue;
        }
        if let Some((key, value)) = line.split_once('=')
            && key.trim() == mime
        {
            return normalize_values(value);
        }
    }
    Vec::new()
}

fn valid_ids(ids: &[String], catalog: &[DesktopApplication]) -> Vec<String> {
    ids.iter()
        .filter_map(|id| {
            let normalized = normalize_id(id);
            catalog
                .iter()
                .any(|app| app.id == normalized && app.usable())
                .then_some(normalized)
        })
        .fold(Vec::new(), |mut out, id| {
            if !out.contains(&id) {
                out.push(id);
            }
            out
        })
}

fn mime_matches(types: &[String], mime: &str) -> bool {
    types.iter().any(|candidate| {
        candidate == mime
            || (candidate.ends_with("/*") && mime.starts_with(&candidate[..candidate.len() - 1]))
    })
}

fn utf16_cmp(a: &str, b: &str) -> std::cmp::Ordering {
    a.encode_utf16().cmp(b.encode_utf16())
}

pub fn query(
    mime: &str,
    paths: &[String],
    catalog: &[DesktopApplication],
    defaults: bool,
) -> Vec<String> {
    let mut associations: Vec<String> = catalog
        .iter()
        .filter(|app| mime_matches(&app.mime_types, mime))
        .map(|app| app.id.clone())
        .collect();
    associations.sort_by(|a, b| utf16_cmp(a, b));
    associations.dedup();
    for path in paths.iter().rev() {
        let content = fs::read(path)
            .map(|bytes| {
                let text = String::from_utf8_lossy(&bytes);
                text.strip_prefix('\u{feff}').unwrap_or(&text).to_owned()
            })
            .unwrap_or_default();
        let lines = split_lines(&content);
        for id in values_for(&lines, "[Removed Associations]", mime) {
            associations.retain(|current| current != &id);
        }
        let valid = valid_ids(&values_for(&lines, "[Default Applications]", mime), catalog);
        for id in valid.iter().rev() {
            associations.retain(|current| current != id);
            associations.insert(0, id.clone());
        }
        let valid = valid_ids(&values_for(&lines, "[Added Associations]", mime), catalog);
        for id in valid.iter().rev() {
            associations.retain(|current| current != id);
            associations.insert(0, id.clone());
        }
    }
    if !defaults {
        return associations;
    }
    for path in paths {
        let content = fs::read(path)
            .map(|bytes| {
                let text = String::from_utf8_lossy(&bytes);
                text.strip_prefix('\u{feff}').unwrap_or(&text).to_owned()
            })
            .unwrap_or_default();
        let selected: Vec<String> = valid_ids(
            &values_for(&split_lines(&content), "[Default Applications]", mime),
            catalog,
        )
        .into_iter()
        .filter(|id| associations.contains(id))
        .collect();
        if !selected.is_empty() {
            return selected;
        }
    }
    associations
}

pub fn valid_default(mime: &str, id: &str, catalog: &[DesktopApplication]) -> bool {
    !mime.trim().is_empty() && valid_ids(&[id.to_owned()], catalog).len() == 1
}

fn update_value(lines: &mut Vec<String>, section: &str, mime: &str, values: &[String]) -> bool {
    if mime.trim().is_empty() {
        return false;
    }
    let serialized = if values.is_empty() {
        String::new()
    } else {
        format!("{};", values.join(";"))
    };
    let replacement = format!("{mime}={serialized}");
    if let Some(start) = lines.iter().position(|line| line.trim() == section) {
        let end = section_end(lines, start);
        for line in &mut lines[start + 1..end] {
            if let Some((key, _)) = line.trim().split_once('=')
                && key.trim() == mime
            {
                *line = replacement;
                return true;
            }
        }
        lines.insert(end, replacement);
    } else {
        if !lines.is_empty() && !lines.last().is_some_and(String::is_empty) {
            lines.push(String::new());
        }
        lines.push(section.into());
        lines.push(replacement);
    }
    true
}

pub fn prepare_update(
    contents: &str,
    mime: &str,
    id: &str,
    catalog: &[DesktopApplication],
) -> Option<String> {
    let mime = mime.trim();
    let id = normalize_id(id);
    if mime.is_empty() || id.is_empty() || !valid_default(mime, &id, catalog) {
        return None;
    }
    let mut lines = split_lines(contents);
    let mut defaults = values_for(&lines, "[Default Applications]", mime);
    defaults.retain(|value| value != &id);
    defaults.insert(0, id.clone());
    let mut added = values_for(&lines, "[Added Associations]", mime);
    added.retain(|value| value != &id);
    added.insert(0, id.clone());
    let mut removed = values_for(&lines, "[Removed Associations]", mime);
    removed.retain(|value| value != &id);
    if !update_value(&mut lines, "[Default Applications]", mime, &defaults)
        || !update_value(&mut lines, "[Added Associations]", mime, &added)
        || !update_value(&mut lines, "[Removed Associations]", mime, &removed)
    {
        return None;
    }
    let mut output = lines.join("\n");
    if lines.is_empty() || !lines.last().is_some_and(String::is_empty) {
        output.push('\n');
    }
    Some(output)
}

pub fn update_file(
    path: &Path,
    mime: &str,
    id: &str,
    catalog: &[DesktopApplication],
) -> std::io::Result<()> {
    let contents = fs::read(path).unwrap_or_default();
    let text = String::from_utf8_lossy(&contents);
    let text = text.strip_prefix('\u{feff}').unwrap_or(&text);
    let output = prepare_update(text, mime, id, catalog).ok_or(std::io::ErrorKind::InvalidInput)?;
    crate::recent::save_atomic(path, output.as_bytes())
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::time::{SystemTime, UNIX_EPOCH};

    #[test]
    fn path_selection_uses_qt_utf16_trim_rules_without_rewriting_input() {
        let blank = MimePathSelection::from_qt_utf16(&[0x2003, 0x3000]);
        assert!(!blank.is_explicit());
        let explicit = MimePathSelection::from_qt_utf16(&[0x0020, 0xd800, 0x0020]);
        assert!(explicit.is_explicit());
        // An unpaired surrogate remains non-whitespace and needs no UTF-8 conversion.
        assert!(MimePathSelection::from_qt_utf16(&[0xd800]).is_explicit());
    }

    fn app(id: &str, mime_types: &[&str]) -> DesktopApplication {
        DesktopApplication {
            id: id.into(),
            name: id.into(),
            icon: String::new(),
            path: String::new(),
            exec: "run".into(),
            kind: "Application".into(),
            mime_types: mime_types.iter().map(|s| s.to_string()).collect(),
            hidden: false,
            no_display: false,
        }
    }

    #[test]
    fn file_update_reads_latest_contents_and_preserves_unrelated_data() {
        let dir = tempfile::tempdir().unwrap();
        let file = dir.path().join("mimeapps.list");
        fs::write(&file, "# kept\n[Unrelated]\nvalue=keep\n").unwrap();
        let catalog = vec![app("editor.desktop", &[])];
        update_file(&file, "text/plain", "editor.desktop", &catalog).unwrap();
        let result = fs::read_to_string(file).unwrap();
        assert!(result.starts_with("# kept\n[Unrelated]\nvalue=keep\n"));
        assert!(result.contains("text/plain=editor.desktop;"));
    }

    #[cfg(unix)]
    #[test]
    fn file_update_preserves_symbolic_link_and_existing_permissions() {
        use std::os::unix::fs::{PermissionsExt, symlink};
        let dir = tempfile::tempdir().unwrap();
        let target = dir.path().join("target.list");
        let link = dir.path().join("mimeapps.list");
        fs::write(&target, "# original\n").unwrap();
        fs::set_permissions(&target, fs::Permissions::from_mode(0o640)).unwrap();
        symlink("target.list", &link).unwrap();
        update_file(
            &link,
            "text/plain",
            "editor.desktop",
            &[app("editor.desktop", &[])],
        )
        .unwrap();
        assert!(
            fs::symlink_metadata(&link)
                .unwrap()
                .file_type()
                .is_symlink()
        );
        assert!(
            fs::read_to_string(&target)
                .unwrap()
                .starts_with("# original\n")
        );
        assert_eq!(
            fs::metadata(target).unwrap().permissions().mode() & 0o777,
            0o640
        );
    }

    fn temp_file(contents: &str) -> String {
        let stamp = SystemTime::now()
            .duration_since(UNIX_EPOCH)
            .unwrap()
            .as_nanos();
        let path = std::env::temp_dir().join(format!("mime-apps-{stamp}.list"));
        fs::write(&path, contents).unwrap();
        path.to_string_lossy().into_owned()
    }

    #[test]
    fn xdg_parses_trimmed_scalars_and_untrimmed_list_components() {
        let env = vec![
            ("HOME".into(), "  relative/home  ".into()),
            ("XDG_CONFIG_DIRS".into(), " one : :two ".into()),
            (
                "XDG_CURRENT_DESKTOP".into(),
                " GNOME :Astrea:gnome::".into(),
            ),
        ];
        let paths = XdgPaths::from_environment(&env, "/fallback");
        assert_eq!(paths.home, "relative/home");
        assert_eq!(paths.config_dirs, vec!["one ", " ", "two"]);
        assert_eq!(paths.desktop_names(), vec!["gnome", "astrea"]);
        assert_eq!(paths.config_home, "relative/home/.config");
    }

    #[test]
    fn xdg_search_order_contains_desktop_specific_then_generic_without_dedup() {
        let paths = XdgPaths {
            config_home: "".into(),
            config_dirs: vec!["rel/../etc".into()],
            data_home: "".into(),
            data_dirs: vec![],
            current_desktop: "KDE: KDE".into(),
            ..Default::default()
        };
        let locations = paths.mime_search_locations();
        assert_eq!(
            locations,
            vec![
                ("rel/../etc/kde-mimeapps.list".into(), true),
                ("rel/../etc/mimeapps.list".into(), false),
                ("./applications/kde-mimeapps.list".into(), true),
                ("./applications/mimeapps.list".into(), false)
            ]
        );
        assert_eq!(paths.application_roots(), vec!["applications"]);
    }

    #[test]
    fn qdir_file_path_preserves_relative_segments_and_removes_one_trailing_slash() {
        assert_eq!(join_path("", "mimeapps.list"), "./mimeapps.list");
        assert_eq!(join_path(".", "mimeapps.list"), "./mimeapps.list");
        assert_eq!(
            join_path("./config/../settings", "mimeapps.list"),
            "./config/../settings/mimeapps.list"
        );
        assert_eq!(
            join_path("/cfg/a/../b//", "mimeapps.list"),
            "/cfg/a/../b/mimeapps.list"
        );
        assert_eq!(
            join_path("//host/path/", "mimeapps.list"),
            "//host/path/mimeapps.list"
        );

        let paths = XdgPaths {
            config_home: String::new(),
            config_dirs: Vec::new(),
            data_home: String::new(),
            data_dirs: Vec::new(),
            ..Default::default()
        };
        assert_eq!(
            paths.mime_search_locations(),
            vec![("./applications/mimeapps.list".into(), false)]
        );
    }

    #[test]
    fn query_applies_removal_defaults_then_added_in_priority_order() {
        let catalog = vec![
            app("z.desktop", &["text/plain"]),
            app("a.desktop", &["text/plain"]),
            app("b.desktop", &["text/*"]),
            app("unused.desktop", &[]),
        ];
        let low = temp_file(
            "[Default Applications]\ntext/plain=z.desktop;\n[Added Associations]\ntext/plain=b.desktop;\n",
        );
        let high = temp_file(
            "[Removed Associations]\ntext/plain=b.desktop;\n[Default Applications]\ntext/plain=a.desktop;\n[Added Associations]\ntext/plain=z.desktop;\n",
        );
        let paths = vec![high.clone(), low.clone()];
        assert_eq!(
            query("text/plain", &paths, &catalog, false),
            vec!["z.desktop", "a.desktop"]
        );
        assert_eq!(
            query("text/plain", &paths, &catalog, true),
            vec!["a.desktop"]
        );
        fs::remove_file(low).ok();
        fs::remove_file(high).ok();
    }

    #[test]
    fn update_preserves_duplicates_comments_crlf_and_trailing_blank_lines() {
        let catalog = vec![app("org.example.Editor.desktop", &[])];
        let input = "# note\r\n[Default Applications]\r\ntext/plain=old.desktop;;\r\ntext/plain=duplicate.desktop;\r\nmalformed\r\n[Added Associations]\r\ntext/plain=old.desktop;\r\n[Removed Associations]\r\ntext/plain=org.example.Editor.desktop;other.desktop;\r\n\r\n";
        let output = prepare_update(input, " text/plain ", "org.example.Editor", &catalog).unwrap();
        assert!(output.starts_with("# note\r\n[Default Applications]\r\ntext/plain=org.example.Editor.desktop;old.desktop;\ntext/plain=duplicate.desktop;\r\nmalformed\r\n"));
        assert!(output.contains(
            "[Added Associations]\r\ntext/plain=org.example.Editor.desktop;old.desktop;\n"
        ));
        assert!(output.contains("[Removed Associations]\r\ntext/plain=other.desktop;\n"));
        assert!(output.ends_with("\n\r\n"));
    }

    #[test]
    fn query_keeps_literal_keys_and_strips_one_utf8_bom() {
        let catalog = vec![
            app("a.desktop", &["application/*"]),
            app("b.desktop", &["application/pdf"]),
        ];
        let path = temp_file("\u{feff}[Default Applications]\napplication/pdf=b.desktop;\n");
        assert_eq!(
            query(
                "application/pdf",
                std::slice::from_ref(&path),
                &catalog,
                true
            ),
            vec!["b.desktop"]
        );
        fs::write(
            &path,
            "[Default Applications]\napplication/pdf=b.desktop;\napplication=wrong.desktop;\n",
        )
        .unwrap();
        assert_eq!(
            query(
                "application/pdf",
                std::slice::from_ref(&path),
                &catalog,
                true
            ),
            vec!["b.desktop"]
        );
        fs::remove_file(path).ok();
    }

    #[test]
    fn unicode_catalog_order_uses_utf16_code_units() {
        let catalog = vec![
            app("\u{10000}.desktop", &["x/y"]),
            app("\u{e000}.desktop", &["x/y"]),
        ];
        assert_eq!(
            query("x/y", &[], &catalog, false),
            vec!["\u{10000}.desktop", "\u{e000}.desktop"]
        );
    }

    #[test]
    fn clean_path_preserves_parent_segments_above_absolute_root() {
        assert_eq!(clean_path("/a/../../b"), "/../b");
    }

    #[test]
    fn catalog_keys_are_used_verbatim_for_initial_associations_and_validation() {
        let catalog = vec![app("dir/../a.desktop", &["x/y"])];
        assert_eq!(query("x/y", &[], &catalog, false), vec!["dir/../a.desktop"]);
        assert!(!valid_default("x/y", "a.desktop", &catalog));
        assert!(!valid_default("x/y", "dir/../a.desktop", &catalog));
    }
}
