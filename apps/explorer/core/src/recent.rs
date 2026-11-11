use crate::desktop::DesktopApplication;

#[cfg(test)]
mod tests {
    use super::*;
    use std::fs;
    use std::path::PathBuf;
    use std::sync::atomic::{AtomicU64, Ordering};

    static NEXT_TEMP: AtomicU64 = AtomicU64::new(0);
    struct TempDir(PathBuf);

    impl TempDir {
        fn new() -> Self {
            let id = NEXT_TEMP.fetch_add(1, Ordering::Relaxed);
            let path =
                std::env::temp_dir().join(format!("orbit-recent-{}-{id}", std::process::id()));
            fs::create_dir_all(&path).unwrap();
            Self(path)
        }
        fn file(&self, name: &str, data: &[u8]) -> String {
            let path = self.0.join(name);
            fs::write(&path, data).unwrap();
            path.to_string_lossy().into_owned()
        }
    }
    impl Drop for TempDir {
        fn drop(&mut self) {
            let _ = fs::remove_dir_all(&self.0);
        }
    }

    #[derive(Default)]
    struct TestPlatform;
    impl Platform for TestPlatform {
        fn resolve_desktop(&mut self, _id: &str) -> Option<DesktopApplication> {
            None
        }
        fn local_path(&mut self, url: &str) -> Option<String> {
            url.strip_prefix("file://").map(str::to_owned)
        }
        fn timestamp(&mut self, text: &str) -> i64 {
            match text {
                "old" => 10,
                "new" => 30,
                "middle" => 20,
                _ => 0,
            }
        }
    }

    #[cfg(unix)]
    #[test]
    fn saving_through_a_symlink_preserves_the_link_and_target_permissions() {
        use std::os::unix::fs::{PermissionsExt, symlink};

        let dir = TempDir::new();
        let target = dir.file("original.json", b"old");
        fs::set_permissions(&target, fs::Permissions::from_mode(0o640)).unwrap();
        let link = dir.0.join("finder.json");
        symlink("original.json", &link).unwrap();

        save_finder(&link, &[], &[]).unwrap();

        assert_eq!(fs::read_link(link).unwrap(), Path::new("original.json"));
        assert_eq!(fs::read(&target).unwrap(), b"[]");
        assert_eq!(
            fs::metadata(target).unwrap().permissions().mode() & 0o777,
            0o640
        );
    }

    #[test]
    fn object_integer_matches_qt_integral_float_and_invalid_number_rules() {
        let object: Map<String, Value> = serde_json::from_str(
            r#"{"integer":1.0,"fraction":1.5,"huge":1e40,"text":" 23 ","bad":"x"}"#,
        )
        .unwrap();
        assert_eq!(object_integer(&object, "integer", 8), 1);
        assert_eq!(object_integer(&object, "fraction", 8), 0);
        assert_eq!(object_integer(&object, "huge", 8), 0);
        assert_eq!(object_integer(&object, "text", 8), 23);
        assert_eq!(object_integer(&object, "bad", 8), 8);
    }

    #[test]
    fn pre_epoch_file_times_remain_negative_milliseconds() {
        assert_eq!(
            system_time_millis(std::time::UNIX_EPOCH - std::time::Duration::from_millis(25)),
            Some(-25)
        );
    }

    #[test]
    fn dotfile_suffix_matches_qfileinfo_suffix() {
        assert_eq!(derived_kind("/tmp/.bashrc", false), "BASHRC");
    }

    #[test]
    fn absolute_directory_path_preserves_trailing_slash_identity_and_display_name() {
        let dir = TempDir::new();
        let folder = dir.0.join("folder");
        fs::create_dir(&folder).unwrap();
        let raw = format!("{}/", folder.display());
        let record = metadata_record(&raw, 1, "launch", None).unwrap();
        assert_eq!(record.path, raw);
        assert_eq!(record.file_name, raw);
    }

    #[test]
    fn dot_and_dotdot_paths_keep_qfileinfo_display_names() {
        let dir = TempDir::new();
        let folder = dir.0.join("folder");
        fs::create_dir(&folder).unwrap();
        let dot = metadata_record(&format!("{}/.", folder.display()), 1, "launch", None).unwrap();
        assert_eq!(dot.path, folder.to_string_lossy());
        assert_eq!(dot.file_name, ".");
        let parent =
            metadata_record(&format!("{}/..", folder.display()), 1, "launch", None).unwrap();
        assert_eq!(parent.path, dir.0.to_string_lossy());
        assert_eq!(parent.file_name, "..");
    }

    #[test]
    fn clean_path_preserves_parent_segments_above_root() {
        assert_eq!(absolute_path("/a/../../b").as_deref(), Some("/../b"));
    }

    #[cfg(unix)]
    #[test]
    fn metadata_uses_original_path_before_normalizing_stored_identity() {
        use std::os::unix::fs::symlink;
        let dir = TempDir::new();
        let target = dir.0.join("target");
        fs::create_dir_all(target.join("sub")).unwrap();
        fs::write(target.join("file.txt"), b"through symlink parent").unwrap();
        symlink(target.join("sub"), dir.0.join("link")).unwrap();
        let raw = dir
            .0
            .join("link/../file.txt")
            .to_string_lossy()
            .into_owned();
        let record = metadata_record(&raw, 1, "launch", None).unwrap();
        assert_eq!(record.path, dir.0.join("file.txt").to_string_lossy());
        assert_eq!(record.size, 22);
    }

    #[test]
    fn merge_equal_timestamp_uses_later_record_and_keeps_first_path_order() {
        assert_eq!(
            merge_indices(
                &[
                    ("a".into(), 7),
                    ("b".into(), 7),
                    ("a".into(), 7),
                    ("c".into(), 9)
                ],
                10
            ),
            vec![3, 2, 1]
        );
    }

    #[test]
    fn finder_streams_escaped_braces_and_keeps_stale_stored_metadata() {
        let dir = TempDir::new();
        let finder = dir.file("finder.json", br#"[{"filePath":"/gone/a.txt","fileName":"A {quoted} \\\"name","fileSize":42,"fileKind":"TXT","lastAccessed":50,"recentSource":"third-party"}]"#);
        let loaded = load_sources(
            &SourcePaths {
                finder,
                launch: String::new(),
                xbel: String::new(),
            },
            10,
            &mut TestPlatform,
        );
        assert_eq!(loaded.len(), 1);
        assert_eq!(loaded[0].path, "/gone/a.txt");
        assert_eq!(loaded[0].size, 42);
        assert_eq!(loaded[0].source, "third-party");
    }

    #[test]
    fn finder_oversized_object_is_discarded_across_chunk_boundaries() {
        let dir = TempDir::new();
        let mut payload = b"[{\"filePath\":\"/too-large\",\"padding\":\"".to_vec();
        payload.extend(std::iter::repeat_n(b'x', 1024 * 1024));
        payload.extend_from_slice(b"\"},{\"filePath\":\"/kept\",\"lastAccessed\":2}]");
        let finder = dir.file("finder.json", &payload);
        let loaded = load_sources(
            &SourcePaths {
                finder,
                launch: String::new(),
                xbel: String::new(),
            },
            10,
            &mut TestPlatform,
        );
        assert_eq!(loaded.len(), 1);
        assert_eq!(loaded[0].path, "/kept");
    }

    #[test]
    fn launch_reverse_order_wins_duplicate_and_stops_at_unique_limit() {
        let dir = TempDir::new();
        let target_a = dir.file("a.txt", b"a");
        let target_b = dir.file("b.txt", b"b");
        let launch = dir.file("launch.jsonl", format!("{{\"status\":\"ok\",\"kind\":\"file\",\"target\":{target_a:?},\"timestamp_ms\":900}}\n{{\"status\":\"ok\",\"kind\":\"file\",\"target\":{target_b:?},\"timestamp_ms\":200}}\n{{\"status\":\"ok\",\"kind\":\"file\",\"target\":{target_a:?},\"timestamp_ms\":100}}\n").as_bytes());
        let loaded = load_sources(
            &SourcePaths {
                finder: String::new(),
                launch,
                xbel: String::new(),
            },
            1,
            &mut TestPlatform,
        );
        assert_eq!(loaded.len(), 1);
        assert_eq!(loaded[0].path, target_a);
        assert_eq!(loaded[0].last_accessed, 100);
    }

    #[test]
    fn launch_discards_oversized_jsonl_record_across_chunks() {
        let dir = TempDir::new();
        let kept = dir.file("kept.txt", b"kept");
        let mut payload = format!("{{\"status\":\"ok\",\"kind\":\"file\",\"target\":{kept:?},\"timestamp_ms\":1}}\n{{\"padding\":\"").into_bytes();
        payload.extend(std::iter::repeat_n(b'x', 1024 * 1024));
        payload.extend_from_slice(b"\"}\n");
        let launch = dir.file("oversized.jsonl", &payload);
        let loaded = load_sources(
            &SourcePaths {
                finder: String::new(),
                launch,
                xbel: String::new(),
            },
            10,
            &mut TestPlatform,
        );
        assert_eq!(loaded.len(), 1);
        assert_eq!(loaded[0].path, kept);
    }

    #[test]
    fn xbel_decodes_escaped_url_attribute() {
        let dir = TempDir::new();
        let item = dir.file("a&b.txt", b"item");
        let xbel = dir.file(
            "escaped.xbel",
            format!(
                "<xbel><bookmark href=\"file://{}\" visited=\"new\"/></xbel>",
                item.replace('&', "&amp;")
            )
            .as_bytes(),
        );
        let loaded = load_sources(
            &SourcePaths {
                finder: String::new(),
                launch: String::new(),
                xbel,
            },
            10,
            &mut TestPlatform,
        );
        assert_eq!(loaded.len(), 1);
        assert_eq!(loaded[0].path, item);
    }

    #[test]
    fn xbel_stops_after_malformed_xml_and_retains_newest_candidate() {
        let dir = TempDir::new();
        let first = dir.file("first.txt", b"first");
        let second = dir.file("second.txt", b"second");
        let href1 = format!("file://{first}");
        let href2 = format!("file://{second}");
        let xbel = dir.file("recent.xbel", format!("<xbel><bookmark href=\"{href1}\" visited=\"old\"/><bookmark href=\"{href2}\" visited=\"new\"/><oops>").as_bytes());
        let loaded = load_sources(
            &SourcePaths {
                finder: String::new(),
                launch: String::new(),
                xbel,
            },
            10,
            &mut TestPlatform,
        );
        assert_eq!(loaded.len(), 2);
        assert_eq!(loaded[0].path, second);
        assert_eq!(loaded[0].last_accessed, 30);
    }

    #[test]
    fn xbel_namespace_uses_local_bookmark_name() {
        let dir = TempDir::new();
        let item = dir.file("namespaced.txt", b"item");
        let xbel = dir.file("namespaced.xbel", format!("<xbel xmlns:n=\"urn:test\"><n:bookmark href=\"file://{item}\" visited=\"new\"/></xbel>").as_bytes());
        let loaded = load_sources(
            &SourcePaths {
                finder: String::new(),
                launch: String::new(),
                xbel,
            },
            10,
            &mut TestPlatform,
        );
        assert_eq!(loaded.len(), 1);
        assert_eq!(loaded[0].path, item);
    }

    #[test]
    fn xbel_stops_after_malformed_bookmark_attributes() {
        let dir = TempDir::new();
        let first = dir.file("first.xml", b"first");
        let later = dir.file("later.xml", b"later");
        let malformed = dir.file("malformed.xbel", format!("<xbel><bookmark href=\"file://{first}\"/><bookmark href=\"file://{later}\" broken==\"x\"/><bookmark href=\"file://{later}\"/></xbel>").as_bytes());
        let loaded = load_sources(
            &SourcePaths {
                finder: String::new(),
                launch: String::new(),
                xbel: malformed,
            },
            10,
            &mut TestPlatform,
        );
        assert_eq!(loaded.len(), 1);
        assert_eq!(loaded[0].path, first);
    }

    #[test]
    fn xbel_stops_after_malformed_non_bookmark_attributes() {
        let dir = TempDir::new();
        let first = dir.file("first-metadata.xml", b"first");
        let later = dir.file("later-metadata.xml", b"later");
        let malformed = dir.file("malformed-metadata.xbel", format!("<xbel><bookmark href=\"file://{first}\"/><meta broken==\"x\"/><bookmark href=\"file://{later}\"/></xbel>").as_bytes());
        let loaded = load_sources(
            &SourcePaths {
                finder: String::new(),
                launch: String::new(),
                xbel: malformed,
            },
            10,
            &mut TestPlatform,
        );
        assert_eq!(loaded.len(), 1);
        assert_eq!(loaded[0].path, first);
    }

    #[test]
    fn xbel_stops_after_duplicate_bookmark_attributes() {
        let dir = TempDir::new();
        let first = dir.file("first-duplicate.xml", b"first");
        let later = dir.file("later-duplicate.xml", b"later");
        let malformed = dir.file("duplicate-attributes.xbel", format!("<xbel><bookmark href=\"file://{first}\"/><bookmark href=\"file://{later}\" href=\"file://{later}\"/><bookmark href=\"file://{later}\"/></xbel>").as_bytes());
        let loaded = load_sources(
            &SourcePaths {
                finder: String::new(),
                launch: String::new(),
                xbel: malformed,
            },
            10,
            &mut TestPlatform,
        );
        assert_eq!(loaded.len(), 1);
        assert_eq!(loaded[0].path, first);
    }

    #[test]
    fn xbel_does_not_accept_a_second_document_root() {
        let dir = TempDir::new();
        let first = dir.file("first-root.xml", b"first");
        let second = dir.file("second-root.xml", b"second");
        let malformed = dir.file("two-roots.xbel", format!("<xbel><bookmark href=\"file://{first}\"/></xbel><xbel><bookmark href=\"file://{second}\"/></xbel>").as_bytes());
        let loaded = load_sources(
            &SourcePaths {
                finder: String::new(),
                launch: String::new(),
                xbel: malformed,
            },
            10,
            &mut TestPlatform,
        );
        assert_eq!(loaded.len(), 1);
        assert_eq!(loaded[0].path, first);
    }

    #[test]
    fn serialization_matches_finder_schema_and_overlays_modified_iso() {
        let records = [RecentRecord {
            file_name: "example.txt".into(),
            path: "/tmp/example.txt".into(),
            file_url: Some("file:///tmp/example.txt".into()),
            is_dir: false,
            executable: true,
            hidden: false,
            size: 4,
            modified_ms: Some(100),
            kind: "TXT".into(),
            preview_url: Some("file:///tmp/example.txt".into()),
            native_preview: true,
            icon_name: "text-x-generic".into(),
            last_accessed: 100,
            source: "launch".into(),
        }];
        let json: serde_json::Value = serde_json::from_str(&serialize_records(
            &records,
            &["1970-01-01T00:00:00.100Z".into()],
        ))
        .unwrap();
        assert_eq!(json[0]["recentSource"], "finder");
        assert_eq!(json[0]["fileModified"], "1970-01-01T00:00:00.100Z");
        assert_eq!(json[0]["filePreviewUrl"], "file:///tmp/example.txt");
        assert!(json[0].get("native_preview").is_none());
        assert_eq!(json[0]["fileSize"], 4);
    }
}

use serde_json::{Map, Value};
use std::collections::HashSet;
use std::fs::{self, File, Metadata};
use std::io::{self, Read, Seek, SeekFrom, Write};
use std::path::{Component, Path, PathBuf};

const CHUNK_SIZE: usize = 64 * 1024;
const MAX_RECORD_BYTES: usize = 1024 * 1024;

#[derive(Clone, Default, Debug, PartialEq, Eq)]
pub struct RecentRecord {
    pub file_name: String,
    pub path: String,
    pub file_url: Option<String>,
    pub is_dir: bool,
    pub executable: bool,
    pub hidden: bool,
    pub size: i64,
    pub modified_ms: Option<i64>,
    pub kind: String,
    pub preview_url: Option<String>,
    pub native_preview: bool,
    pub icon_name: String,
    pub last_accessed: i64,
    pub source: String,
}

pub trait Platform {
    fn resolve_desktop(&mut self, id: &str) -> Option<DesktopApplication>;
    fn local_path(&mut self, url: &str) -> Option<String>;
    fn timestamp(&mut self, text: &str) -> i64;
}

#[derive(Clone, Default, Debug, PartialEq, Eq)]
pub struct SourcePaths {
    pub finder: String,
    pub launch: String,
    pub xbel: String,
}

/// Load and merge Finder, launch-history, and XBEL sources in precedence order.
pub fn load_sources(
    paths: &SourcePaths,
    limit: i32,
    platform: &mut impl Platform,
) -> Vec<RecentRecord> {
    if limit <= 0 {
        return Vec::new();
    }
    let cap = limit as usize;
    let mut records = load_finder(&paths.finder, cap);
    records.extend(load_launch(&paths.launch, cap, platform));
    records.extend(load_xbel(&paths.xbel, cap, platform));
    let indices = merge_indices(
        &records
            .iter()
            .map(|r| (r.path.clone(), r.last_accessed))
            .collect::<Vec<_>>(),
        limit,
    );
    indices.into_iter().map(|i| records[i].clone()).collect()
}

/// Return stable descending timestamp indexes, replacing equal-timestamp duplicates with the later record.
pub fn merge_indices(inputs: &[(String, i64)], limit: i32) -> Vec<usize> {
    if limit <= 0 {
        return Vec::new();
    }
    let mut order = Vec::<usize>::new();
    let mut positions = std::collections::HashMap::<&str, usize>::new();
    for (index, (path, _)) in inputs.iter().enumerate() {
        if path.is_empty() {
            continue;
        }
        if let Some(&position) = positions.get(path.as_str()) {
            let old = order[position];
            if inputs[index].1 >= inputs[old].1 {
                order[position] = index;
            }
        } else {
            positions.insert(path, order.len());
            order.push(index);
        }
    }
    order.sort_by(|&a, &b| inputs[b].1.cmp(&inputs[a].1));
    order.truncate(limit as usize);
    order
}

pub(crate) fn save_parent(path: &Path) -> &Path {
    path.parent()
        .filter(|parent| !parent.as_os_str().is_empty())
        .unwrap_or_else(|| Path::new("."))
}

pub(crate) fn save_target(path: &Path) -> io::Result<PathBuf> {
    let mut target = path.to_owned();
    for _ in 0..40 {
        match fs::read_link(&target) {
            Ok(link) => target = save_parent(&target).join(link),
            Err(error)
                if matches!(
                    error.kind(),
                    io::ErrorKind::InvalidInput | io::ErrorKind::NotFound
                ) =>
            {
                return Ok(target);
            }
            Err(error) => return Err(error),
        }
    }
    Err(io::Error::new(
        io::ErrorKind::InvalidInput,
        "too many symbolic links in Recent storage path",
    ))
}

pub fn save_finder(path: &Path, records: &[RecentRecord], dates: &[String]) -> io::Result<()> {
    save_atomic(path, serialize_records(records, dates).as_bytes())
}

pub(crate) fn save_atomic(path: &Path, contents: &[u8]) -> io::Result<()> {
    if path.file_name().is_none() {
        return Err(io::Error::new(
            io::ErrorKind::InvalidInput,
            "invalid Recent storage path",
        ));
    }
    fs::create_dir_all(save_parent(path))?;
    save_atomic_existing_parent(path, contents)
}

pub(crate) fn save_atomic_existing_parent(path: &Path, contents: &[u8]) -> io::Result<()> {
    if path.file_name().is_none() {
        return Err(io::Error::new(
            io::ErrorKind::InvalidInput,
            "invalid storage path",
        ));
    }
    let target = save_target(path)?;
    let existing_permissions = match fs::metadata(&target) {
        Ok(metadata) if metadata.is_file() => {
            // Opening without truncation checks write access before replacing the file.
            File::options().write(true).truncate(false).open(&target)?;
            Some(metadata.permissions())
        }
        Ok(_) => {
            return Err(io::Error::new(
                io::ErrorKind::InvalidInput,
                "Recent storage target is not a regular file",
            ));
        }
        Err(error) if error.kind() == io::ErrorKind::NotFound => None,
        Err(error) => return Err(error),
    };

    let mut builder = tempfile::Builder::new();
    #[cfg(unix)]
    if existing_permissions.is_none() {
        use std::os::unix::fs::PermissionsExt;
        builder.permissions(fs::Permissions::from_mode(0o666));
    }
    let mut file = builder.tempfile_in(save_parent(&target))?;
    file.write_all(contents)?;
    if let Some(permissions) = existing_permissions {
        file.as_file().set_permissions(permissions)?;
    }
    file.as_file().sync_all()?;
    file.persist(target).map_err(|error| error.error)?;
    Ok(())
}

/// Serialize the persisted Finder JSON schema. `modified_iso` is aligned by record index.
pub fn serialize_records(records: &[RecentRecord], modified_iso: &[String]) -> String {
    let values: Vec<Value> = records
        .iter()
        .enumerate()
        .map(|(index, record)| {
            let mut object = Map::new();
            object.insert("fileName".into(), Value::String(record.file_name.clone()));
            object.insert("filePath".into(), Value::String(record.path.clone()));
            object.insert(
                "fileUrl".into(),
                Value::String(record.file_url.clone().unwrap_or_default()),
            );
            object.insert("fileIsDir".into(), Value::Bool(record.is_dir));
            object.insert("fileExecutable".into(), Value::Bool(record.executable));
            object.insert("fileHidden".into(), Value::Bool(record.hidden));
            object.insert("fileSize".into(), Value::Number(record.size.into()));
            object.insert("fileKind".into(), Value::String(record.kind.clone()));
            object.insert(
                "filePreviewUrl".into(),
                Value::String(record.preview_url.clone().unwrap_or_default()),
            );
            object.insert(
                "lastAccessed".into(),
                Value::Number(record.last_accessed.into()),
            );
            object.insert("recentSource".into(), Value::String("finder".into()));
            object.insert(
                "fileIconName".into(),
                Value::String(record.icon_name.clone()),
            );
            if let Some(iso) = modified_iso.get(index).filter(|s| !s.is_empty()) {
                object.insert("fileModified".into(), Value::String(iso.clone()));
            }
            Value::Object(object)
        })
        .collect();
    Value::Array(values).to_string()
}

fn absolute_input_path(path: &str) -> Option<std::path::PathBuf> {
    if path.trim().is_empty() {
        return None;
    }
    let p = Path::new(path);
    Some(if p.is_absolute() {
        p.to_path_buf()
    } else {
        std::env::current_dir().ok()?.join(p)
    })
}

fn absolute_path(path: &str) -> Option<String> {
    let absolute = absolute_input_path(path)?;
    let mut normalized = std::path::PathBuf::new();
    let mut has_root = false;
    for component in absolute.components() {
        match component {
            Component::CurDir => {}
            Component::RootDir => {
                normalized.push(component.as_os_str());
                has_root = true;
            }
            Component::ParentDir => {
                let trailing_parent = normalized.file_name().is_some_and(|name| name == "..");
                if normalized.file_name().is_some() && !trailing_parent {
                    normalized.pop();
                } else {
                    normalized.push("..");
                }
            }
            other => normalized.push(other.as_os_str()),
        }
    }
    let mut result = normalized.to_string_lossy().into_owned();
    if has_root && result.is_empty() {
        result.push('/');
    }
    if path.ends_with('/') && result != "/" && !result.ends_with('/') {
        result.push('/');
    }
    Some(result)
}

fn qfileinfo_file_name(path: &str) -> &str {
    path.rsplit('/').next().unwrap_or("")
}

pub fn access_fallback(
    path: String,
    is_dir: bool,
    qt_facts: Option<(&str, &str, bool, i64)>,
) -> RecentRecord {
    let name = qfileinfo_file_name(&path);
    let suffix = name.rsplit_once('.').map_or("", |(_, suffix)| suffix);
    let (observed_name, observed_suffix, executable, size) = qt_facts.unwrap_or_else(|| {
        let size = fs::metadata(&path).ok().map_or(-1, |metadata| {
            i64::try_from(metadata.len()).unwrap_or(i64::MAX)
        });
        (
            name,
            suffix,
            crate::runtime_paths::access_path(&path, libc::X_OK),
            size,
        )
    });
    let file_name = if observed_name.is_empty() {
        path.clone()
    } else {
        observed_name.to_owned()
    };
    let kind = if is_dir {
        "Folder".into()
    } else {
        observed_suffix.to_uppercase()
    };
    RecentRecord {
        hidden: file_name.starts_with('.'),
        file_name,
        path,
        is_dir,
        executable: !is_dir && executable,
        size: if is_dir { -1 } else { size },
        kind,
        ..RecentRecord::default()
    }
}

fn metadata_record(
    path: &str,
    accessed: i64,
    source: &str,
    kind: Option<&str>,
) -> Option<RecentRecord> {
    let original = absolute_input_path(path)?;
    let normalized = absolute_path(path)?;
    let metadata = fs::metadata(original).ok()?;
    Some(from_metadata(
        normalized, path, &metadata, accessed, source, kind,
    ))
}

fn from_metadata(
    path: String,
    raw_path: &str,
    metadata: &Metadata,
    accessed: i64,
    source: &str,
    kind: Option<&str>,
) -> RecentRecord {
    let is_dir = metadata.is_dir();
    let raw_file_name = qfileinfo_file_name(raw_path);
    let file_name = if raw_file_name.is_empty() {
        path.as_str()
    } else {
        raw_file_name
    }
    .to_owned();
    let modified_ms = metadata.modified().ok().and_then(system_time_millis);
    let last_accessed = if accessed > 0 {
        accessed
    } else {
        modified_ms.unwrap_or(0)
    };
    #[cfg(unix)]
    let executable = !is_dir && {
        use std::os::unix::fs::PermissionsExt;
        metadata.permissions().mode() & 0o111 != 0
    };
    #[cfg(not(unix))]
    let executable = false;
    let kind = kind
        .filter(|s| !s.is_empty())
        .map(str::to_owned)
        .unwrap_or_else(|| derived_kind(&path, is_dir));
    let preview = !is_dir && is_previewable(&path);
    RecentRecord {
        file_name: file_name.clone(),
        path,
        is_dir,
        executable,
        hidden: file_name.starts_with('.'),
        size: if is_dir {
            0
        } else {
            metadata.len().min(i64::MAX as u64) as i64
        },
        modified_ms: Some(last_accessed),
        kind,
        native_preview: preview,
        last_accessed,
        source: source.into(),
        ..RecentRecord::default()
    }
}

fn exact_i64(value: f64) -> Option<i64> {
    if !value.is_finite()
        || value.fract() != 0.0
        || value < i64::MIN as f64
        || value >= 9_223_372_036_854_775_808.0
    {
        return None;
    }
    Some(value as i64)
}

fn system_time_millis(time: std::time::SystemTime) -> Option<i64> {
    match time.duration_since(std::time::UNIX_EPOCH) {
        Ok(duration) => Some(duration.as_millis().min(i64::MAX as u128) as i64),
        Err(error) => Some(-(error.duration().as_millis().min(i64::MAX as u128) as i64)),
    }
}

fn derived_kind(path: &str, is_dir: bool) -> String {
    if is_dir {
        return "Pasta".into();
    }
    let name = Path::new(path)
        .file_name()
        .and_then(|name| name.to_str())
        .unwrap_or("");
    let suffix = name
        .rsplit_once('.')
        .map(|(_, suffix)| suffix)
        .unwrap_or("");
    if suffix.is_empty() {
        "Arquivo".into()
    } else {
        suffix.to_uppercase()
    }
}

fn is_previewable(path: &str) -> bool {
    let lower = path.to_lowercase();
    [
        ".jpg", ".jpeg", ".png", ".gif", ".bmp", ".webp", ".svg", ".avif", ".heic", ".heif",
        ".tiff", ".tif",
    ]
    .iter()
    .any(|ext| lower.ends_with(ext))
}

fn object_integer(object: &Map<String, Value>, key: &str, fallback: i64) -> i64 {
    match object.get(key) {
        Some(Value::Number(n)) => n.as_f64().and_then(exact_i64).unwrap_or(0),
        Some(Value::String(s)) => s.trim().parse().unwrap_or(fallback),
        _ => fallback,
    }
}
fn object_bool(object: &Map<String, Value>, key: &str, fallback: bool) -> bool {
    object.get(key).and_then(Value::as_bool).unwrap_or(fallback)
}
fn string<'a>(object: &'a Map<String, Value>, key: &str) -> &'a str {
    object.get(key).and_then(Value::as_str).unwrap_or("")
}

fn record_from_finder(object: &Map<String, Value>) -> Option<RecentRecord> {
    let raw_path = string(object, "filePath");
    if raw_path.trim().is_empty() {
        return None;
    }
    let path = absolute_path(raw_path)?;
    let accessed = object_integer(object, "lastAccessed", 0);
    let original_path = absolute_input_path(raw_path)?;
    let mut record = if let Ok(metadata) = fs::metadata(original_path) {
        from_metadata(
            path.clone(),
            raw_path,
            &metadata,
            accessed,
            "finder",
            Some(string(object, "fileKind")),
        )
    } else {
        let raw_file_name = qfileinfo_file_name(raw_path);
        let file_name = if raw_file_name.is_empty() {
            raw_path
        } else {
            raw_file_name
        }
        .to_owned();
        RecentRecord {
            path: path.clone(),
            file_name: file_name.clone(),
            is_dir: object_bool(object, "fileIsDir", false),
            executable: object_bool(object, "fileExecutable", false),
            hidden: object_bool(object, "fileHidden", file_name.starts_with('.')),
            size: object_integer(object, "fileSize", -1),
            kind: string(object, "fileKind").into(),
            last_accessed: accessed,
            source: "finder".into(),
            modified_ms: (accessed > 0).then_some(accessed),
            ..RecentRecord::default()
        }
    };
    if let Some(name) = object.get("fileName").and_then(Value::as_str) {
        record.file_name = name.into();
    }
    record.executable = object_bool(object, "fileExecutable", record.executable);
    record.hidden = object_bool(object, "fileHidden", record.hidden);
    if object.contains_key("fileSize") {
        record.size = object_integer(object, "fileSize", record.size);
    }
    if let Some(url) = object.get("fileUrl").and_then(Value::as_str) {
        record.file_url = Some(url.into());
    }
    if let Some(url) = object
        .get("filePreviewUrl")
        .and_then(Value::as_str)
        .filter(|s| !s.is_empty())
    {
        record.preview_url = Some(url.into());
    }
    record.icon_name = string(object, "fileIconName").into();
    record.source = object
        .get("recentSource")
        .and_then(Value::as_str)
        .unwrap_or("finder")
        .into();
    Some(record)
}

fn scan_finder(file: &mut File, mut callback: impl FnMut(&[u8])) {
    let mut chunk = [0_u8; CHUNK_SIZE];
    let (mut depth, mut in_string, mut escaped, mut discarding) = (0_i32, false, false, false);
    let mut object = Vec::new();
    loop {
        let read = match file.read(&mut chunk) {
            Ok(0) | Err(_) => break,
            Ok(n) => n,
        };
        for &byte in &chunk[..read] {
            if depth == 0 {
                if byte == b'{' {
                    depth = 1;
                    object.clear();
                    object.push(byte);
                    discarding = false;
                }
                continue;
            }
            if !discarding {
                object.push(byte);
                if object.len() > MAX_RECORD_BYTES {
                    object.clear();
                    discarding = true;
                }
            }
            if in_string {
                if escaped {
                    escaped = false;
                } else if byte == b'\\' {
                    escaped = true;
                } else if byte == b'"' {
                    in_string = false;
                }
                continue;
            }
            match byte {
                b'"' => in_string = true,
                b'{' => depth += 1,
                b'}' => {
                    depth -= 1;
                    if depth == 0 {
                        if !discarding {
                            callback(&object);
                        }
                        object.clear();
                        in_string = false;
                        escaped = false;
                        discarding = false;
                    }
                }
                _ => {}
            }
        }
    }
}

fn load_finder(path: &str, limit: usize) -> Vec<RecentRecord> {
    if path.trim().is_empty() || limit == 0 {
        return Vec::new();
    }
    let Ok(mut file) = File::open(path) else {
        return Vec::new();
    };
    let mut records = Vec::new();
    scan_finder(&mut file, |bytes| {
        if let Ok(Value::Object(object)) = serde_json::from_slice(bytes)
            && let Some(record) = record_from_finder(&object)
        {
            retain(&mut records, record, limit);
        }
    });
    records
}

fn retain(records: &mut Vec<RecentRecord>, record: RecentRecord, limit: usize) {
    if record.path.is_empty() || limit == 0 {
        return;
    }
    records.push(record);
    records.sort_by_key(|record| std::cmp::Reverse(record.last_accessed));
    records.truncate(limit);
}

fn launch_record(
    object: &Map<String, Value>,
    platform: &mut impl Platform,
) -> Option<RecentRecord> {
    let timestamp = object_integer(object, "timestamp_ms", 0);
    let kind = string(object, "kind");
    match kind {
        "file" => metadata_record(string(object, "target"), timestamp, "launch", None),
        "desktop" => {
            let lookup = object
                .get("argv")
                .and_then(Value::as_array)
                .into_iter()
                .flatten()
                .filter_map(Value::as_str)
                .find(|argument| argument.ends_with(".desktop") && Path::new(argument).is_file())
                .unwrap_or_else(|| string(object, "target"));
            let desktop = platform.resolve_desktop(lookup)?;
            let mut record =
                metadata_record(&desktop.path, timestamp, "launch", Some("Aplicativo"))?;
            record.file_name = desktop.name;
            record.executable = true;
            record.native_preview = false;
            record.icon_name = desktop.icon;
            Some(record)
        }
        _ => None,
    }
}

fn scan_reverse_lines(file: &mut File, mut callback: impl FnMut(&[u8]) -> bool) {
    let Ok(size) = file.metadata().map(|m| m.len()) else {
        return;
    };
    let mut position = size;
    let mut carry = Vec::new();
    let mut oversized = false;
    while position > 0 {
        let start = position.saturating_sub(CHUNK_SIZE as u64);
        if file.seek(SeekFrom::Start(start)).is_err() {
            return;
        }
        let mut chunk = vec![0; (position - start) as usize];
        if file.read_exact(&mut chunk).is_err() {
            return;
        }
        position = start;
        let mut combined = Vec::with_capacity(carry.len() + chunk.len());
        combined.extend_from_slice(&chunk);
        combined.extend_from_slice(&carry);
        let mut end = combined.len();
        for i in (0..combined.len()).rev() {
            if combined[i] == b'\n' {
                if !oversized {
                    let line = trim_ascii(&combined[i + 1..end]);
                    if callback(line) {
                        return;
                    }
                }
                end = i;
                oversized = false;
            }
        }
        carry = combined[..end].to_vec();
        if carry.len() > MAX_RECORD_BYTES {
            carry.clear();
            oversized = true;
        }
    }
    if !carry.is_empty() && !oversized {
        let line = trim_ascii(&carry);
        let _ = callback(line);
    }
}
fn trim_ascii(bytes: &[u8]) -> &[u8] {
    let start = bytes
        .iter()
        .position(|b| !b.is_ascii_whitespace())
        .unwrap_or(bytes.len());
    let end = bytes
        .iter()
        .rposition(|b| !b.is_ascii_whitespace())
        .map_or(start, |i| i + 1);
    &bytes[start..end]
}

fn load_launch(path: &str, limit: usize, platform: &mut impl Platform) -> Vec<RecentRecord> {
    if path.trim().is_empty() || limit == 0 {
        return Vec::new();
    }
    let Ok(mut file) = File::open(path) else {
        return Vec::new();
    };
    let mut records = Vec::new();
    let mut seen = HashSet::new();
    scan_reverse_lines(&mut file, |line| {
        if seen.len() >= limit {
            return true;
        }
        if line.is_empty() {
            return false;
        }
        let Ok(Value::Object(object)) = serde_json::from_slice(line) else {
            return false;
        };
        if string(&object, "status") != "ok" {
            return false;
        }
        if let Some(record) = launch_record(&object, platform)
            && seen.insert(record.path.clone())
        {
            records.push(record);
        }
        seen.len() >= limit
    });
    records
}

fn decoded_xml_attributes(
    event: &quick_xml::events::BytesStart<'_>,
    decoder: quick_xml::encoding::Decoder,
) -> Result<Vec<(Vec<u8>, String)>, ()> {
    let mut attributes = event.attributes();
    attributes.with_checks(true);
    attributes
        .map(|attribute| {
            let attribute = attribute.map_err(|_| ())?;
            let value = attribute
                .decode_and_unescape_value(decoder)
                .map_err(|_| ())?;
            Ok((attribute.key.as_ref().to_vec(), value.into_owned()))
        })
        .collect()
}

fn retain_xbel_bookmark(
    name: &[u8],
    attributes: &[(Vec<u8>, String)],
    records: &mut Vec<RecentRecord>,
    limit: usize,
    platform: &mut impl Platform,
) {
    if name != b"bookmark" {
        return;
    }
    let mut href = None;
    let mut stamps = [0_i64; 3];
    for (key, value) in attributes {
        match key.as_slice() {
            b"href" => href = Some(value.as_str()),
            b"visited" => stamps[0] = platform.timestamp(value),
            b"modified" => stamps[1] = platform.timestamp(value),
            b"added" => stamps[2] = platform.timestamp(value),
            _ => {}
        }
    }
    if let Some(local) = href.and_then(|url| platform.local_path(url))
        && let Some(record) =
            metadata_record(&local, *stamps.iter().max().unwrap_or(&0), "xbel", None)
    {
        retain(records, record, limit);
    }
}

fn load_xbel(path: &str, limit: usize, platform: &mut impl Platform) -> Vec<RecentRecord> {
    if path.trim().is_empty() || limit == 0 {
        return Vec::new();
    }
    let Ok(file) = File::open(path) else {
        return Vec::new();
    };
    let mut reader = quick_xml::Reader::from_reader(std::io::BufReader::new(file));
    reader.config_mut().trim_text(true);
    let mut buffer = Vec::new();
    let mut records = Vec::new();
    let mut root_started = false;
    let mut root_closed = false;
    let mut depth = 0_usize;
    loop {
        match reader.read_event_into(&mut buffer) {
            Ok(quick_xml::events::Event::Start(event)) => {
                if root_closed {
                    break;
                }
                root_started = true;
                depth += 1;
                let attributes = match decoded_xml_attributes(&event, reader.decoder()) {
                    Ok(attributes) => attributes,
                    Err(()) => break,
                };
                retain_xbel_bookmark(
                    event.local_name().as_ref(),
                    &attributes,
                    &mut records,
                    limit,
                    platform,
                );
            }
            Ok(quick_xml::events::Event::Empty(event)) => {
                if root_closed {
                    break;
                }
                if !root_started {
                    root_started = true;
                    root_closed = true;
                }
                let attributes = match decoded_xml_attributes(&event, reader.decoder()) {
                    Ok(attributes) => attributes,
                    Err(()) => break,
                };
                retain_xbel_bookmark(
                    event.local_name().as_ref(),
                    &attributes,
                    &mut records,
                    limit,
                    platform,
                );
            }
            Ok(quick_xml::events::Event::End(_)) => {
                if depth == 0 {
                    break;
                }
                depth -= 1;
                if depth == 0 {
                    root_closed = true;
                }
            }
            Ok(quick_xml::events::Event::Eof) | Err(_) => break,
            _ if root_closed => break,
            _ => {}
        }
        buffer.clear();
    }
    records
}
