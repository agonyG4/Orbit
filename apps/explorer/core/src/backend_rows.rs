//! Decodes listing and device responses once, before projecting them into Qt.
use crate::ExplorerCoreString;
use crate::backend_protocol::{array, free, owned, strip_bom, view};
use serde_json::Value;

pub struct BackendRows {
    rows: Vec<Value>,
    error: String,
}

fn text(row: &Value, key: &str) -> ExplorerCoreString {
    view(row[key].as_str().unwrap_or_default().as_bytes())
}

pub(crate) fn integer(value: &Value) -> i64 {
    if let Some(value) = value.as_i64() {
        return value;
    }
    value
        .as_f64()
        .filter(|n| {
            (-9_223_372_036_854_775_808.0..9_223_372_036_854_775_808.0).contains(n)
                && n.fract() == 0.0
        })
        .map_or(0, |n| n as i64)
}

fn string_list<'a>(row: &'a Value, key: &str) -> &'a [Value] {
    row[key]
        .as_array()
        .filter(|items| items.iter().all(Value::is_string))
        .map_or(&[], Vec::as_slice)
}

fn decode(input: &[u8], kind: u8) -> Result<Vec<Value>, String> {
    let value: Value = serde_json::from_slice(strip_bom(input.trim_ascii()))
        .map_err(|error| format!("JSON parse failed: {error}"))?;
    if kind == 3 {
        if !value.is_object() {
            return Err("top-level JSON must be an object".into());
        }
        if !value["ok"].is_boolean()
            || !value["mountPath"].is_string()
            || !value["message"].is_string()
        {
            return Err("device operation fields have incompatible types".into());
        }
        return Ok(vec![value]);
    }
    let Value::Array(rows) = value else {
        return Err("top-level JSON must be an array".into());
    };
    for row in &rows {
        if !row.is_object() {
            return Err("array entries must be objects".into());
        }
        let schema = if kind == 1 { LISTING } else { DEVICE };
        for &(key, check, expected) in schema {
            if !check(&row[key]) {
                return Err(format!("field '{key}' must be {expected}"));
            }
        }
    }
    Ok(rows)
}

type Field = (&'static str, fn(&Value) -> bool, &'static str);

const LISTING: &[Field] = &[
    ("fileName", Value::is_string, "a string"),
    ("filePath", Value::is_string, "a string"),
    ("fileUrl", Value::is_string, "a string"),
    ("fileIsDir", Value::is_boolean, "a boolean"),
    ("fileExecutable", Value::is_boolean, "a boolean"),
    ("fileHidden", Value::is_boolean, "a boolean"),
    ("fileSize", Value::is_number, "an integer-like number"),
    ("fileModified", Value::is_number, "an integer-like number"),
    ("fileKind", Value::is_string, "a string"),
    ("filePreviewUrl", Value::is_string, "a string"),
    ("fileRemote", Value::is_boolean, "a boolean"),
    ("fileMetadataLimited", Value::is_boolean, "a boolean"),
    ("fileFilesystem", Value::is_string, "a string"),
];

const DEVICE: &[Field] = &[
    ("id", Value::is_string, "a string"),
    ("devicePath", Value::is_string, "a string"),
    ("title", Value::is_string, "a string"),
    ("subtitle", Value::is_string, "a string"),
    ("mountPath", Value::is_string, "a string"),
    ("desiredMountPath", Value::is_string, "a string"),
    ("mounted", Value::is_boolean, "a boolean"),
    ("canMount", Value::is_boolean, "a boolean"),
    ("canUnmount", Value::is_boolean, "a boolean"),
    ("canRemount", Value::is_boolean, "a boolean"),
    ("removable", Value::is_boolean, "a boolean"),
    ("icon", Value::is_string, "a string"),
];

free!(explorer_backend_rows_free, BackendRows);

/// # Safety
/// Input must be readable during the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_rows_decode(
    input: ExplorerCoreString,
    kind: u8,
) -> *mut BackendRows {
    let result = unsafe { array(input.data, input.len) }
        .ok_or_else(|| "invalid input".to_owned())
        .and_then(|input| decode(input, kind));
    owned(Some(match result {
        Ok(rows) => BackendRows {
            rows,
            error: String::new(),
        },
        Err(error) => BackendRows {
            rows: Vec::new(),
            error,
        },
    }))
}

/// # Safety
/// Rows must be live.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_rows_count(rows: *const BackendRows) -> usize {
    unsafe { &*rows }.rows.len()
}

/// # Safety
/// Rows must be live; returned string borrows until free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_rows_error(
    rows: *const BackendRows,
) -> ExplorerCoreString {
    view(unsafe { &*rows }.error.as_bytes())
}

/// # Safety
/// Rows must be live; returned string borrows until free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_listing_name(
    rows: *const BackendRows,
    index: usize,
    emblem: bool,
    item: usize,
) -> ExplorerCoreString {
    let row = unsafe { &*rows }.rows.get(index).unwrap_or(&Value::Null);
    let key = if emblem {
        "fileEmblemNames"
    } else {
        "fileIconNames"
    };
    // The view exposes a nonzero length only after validating the entire list.
    view(
        row[key]
            .get(item)
            .and_then(Value::as_str)
            .unwrap_or_default()
            .as_bytes(),
    )
}

#[repr(C)]
pub struct ListingRow {
    file_name: ExplorerCoreString,
    file_path: ExplorerCoreString,
    file_url: ExplorerCoreString,
    file_is_dir: bool,
    file_executable: bool,
    file_hidden: bool,
    file_size: i64,
    file_modified: i64,
    file_kind: ExplorerCoreString,
    file_preview_url: ExplorerCoreString,
    file_remote: bool,
    file_metadata_limited: bool,
    file_filesystem: ExplorerCoreString,
    file_preview_tier: ExplorerCoreString,
    file_icon_names: usize,
    file_icon_file_url: ExplorerCoreString,
    file_icon_file_version: ExplorerCoreString,
    file_emblem_names: usize,
    file_icon_metadata_ready: bool,
    file_is_symlink: bool,
    file_symlink_broken: bool,
    trash_item_id: ExplorerCoreString,
    trash_info_path: ExplorerCoreString,
    trash_location_id: ExplorerCoreString,
    trash_original_path: ExplorerCoreString,
    trash_deletion_date: ExplorerCoreString,
    trash_mount_topdir: ExplorerCoreString,
    trash_available: bool,
    trash_orphan_state: ExplorerCoreString,
}

/// # Safety
/// Rows must be live; returned strings borrow until free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend__listing_row(
    rows: *const BackendRows,
    index: usize,
) -> ListingRow {
    let row = unsafe { &*rows }.rows.get(index).unwrap_or(&Value::Null);
    ListingRow {
        file_name: text(row, "fileName"),
        file_path: text(row, "filePath"),
        file_url: text(row, "fileUrl"),
        file_is_dir: row["fileIsDir"].as_bool().unwrap_or_default(),
        file_executable: row["fileExecutable"].as_bool().unwrap_or_default(),
        file_hidden: row["fileHidden"].as_bool().unwrap_or_default(),
        file_size: integer(&row["fileSize"]),
        file_modified: integer(&row["fileModified"]),
        file_kind: text(row, "fileKind"),
        file_preview_url: text(row, "filePreviewUrl"),
        file_remote: row["fileRemote"].as_bool().unwrap_or_default(),
        file_metadata_limited: row["fileMetadataLimited"].as_bool().unwrap_or_default(),
        file_filesystem: text(row, "fileFilesystem"),
        file_preview_tier: text(row, "filePreviewTier"),
        file_icon_names: string_list(row, "fileIconNames").len(),
        file_icon_file_url: text(row, "fileIconFileUrl"),
        file_icon_file_version: text(row, "fileIconFileVersion"),
        file_emblem_names: string_list(row, "fileEmblemNames").len(),
        file_icon_metadata_ready: row["fileIconMetadataReady"].as_bool().unwrap_or_default(),
        file_is_symlink: row["fileIsSymlink"].as_bool().unwrap_or_default(),
        file_symlink_broken: row["fileSymlinkBroken"].as_bool().unwrap_or_default(),
        trash_item_id: text(row, "trashItemId"),
        trash_info_path: text(row, "trashInfoPath"),
        trash_location_id: text(row, "trashLocationId"),
        trash_original_path: text(row, "trashOriginalPath"),
        trash_deletion_date: text(row, "trashDeletionDate"),
        trash_mount_topdir: text(row, "trashMountTopdir"),
        trash_available: row["trashAvailable"].as_bool().unwrap_or_default(),
        trash_orphan_state: text(row, "trashOrphanState"),
    }
}

#[repr(C)]
pub struct DeviceRow {
    id: ExplorerCoreString,
    device_path: ExplorerCoreString,
    title: ExplorerCoreString,
    subtitle: ExplorerCoreString,
    mount_path: ExplorerCoreString,
    desired_mount_path: ExplorerCoreString,
    mounted: bool,
    can_mount: bool,
    can_unmount: bool,
    can_remount: bool,
    removable: bool,
    icon: ExplorerCoreString,
}

/// # Safety
/// Rows must be live; returned strings borrow until free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend__device_row(
    rows: *const BackendRows,
    index: usize,
) -> DeviceRow {
    let row = unsafe { &*rows }.rows.get(index).unwrap_or(&Value::Null);
    DeviceRow {
        id: text(row, "id"),
        device_path: text(row, "devicePath"),
        title: text(row, "title"),
        subtitle: text(row, "subtitle"),
        mount_path: text(row, "mountPath"),
        desired_mount_path: text(row, "desiredMountPath"),
        mounted: row["mounted"].as_bool().unwrap_or_default(),
        can_mount: row["canMount"].as_bool().unwrap_or_default(),
        can_unmount: row["canUnmount"].as_bool().unwrap_or_default(),
        can_remount: row["canRemount"].as_bool().unwrap_or_default(),
        removable: row["removable"].as_bool().unwrap_or_default(),
        icon: text(row, "icon"),
    }
}

#[repr(C)]
pub struct DeviceOperationRow {
    ok: bool,
    mount_path: ExplorerCoreString,
    message: ExplorerCoreString,
}

/// # Safety
/// Rows must be live; returned strings borrow until free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend__device_operation_row(
    rows: *const BackendRows,
    index: usize,
) -> DeviceOperationRow {
    let row = unsafe { &*rows }.rows.get(index).unwrap_or(&Value::Null);
    DeviceOperationRow {
        ok: row["ok"].as_bool().unwrap_or_default(),
        mount_path: text(row, "mountPath"),
        message: text(row, "message"),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn rejects_an_entire_listing_if_a_later_required_field_is_invalid() {
        let valid = serde_json::json!({
            "fileName":"hello", "filePath":"/hello", "fileUrl":"file:///hello",
            "fileIsDir":false, "fileExecutable":false, "fileHidden":false,
            "fileSize":12, "fileModified":0, "fileKind":"file", "filePreviewUrl":"",
            "fileRemote":false, "fileMetadataLimited":false, "fileFilesystem":""
        });
        let mut invalid = valid.clone();
        invalid["fileSize"] = Value::String("12".into());
        let payload = serde_json::json!([valid, invalid]).to_string();
        assert_eq!(
            decode(payload.as_bytes(), 1).unwrap_err(),
            "field 'fileSize' must be an integer-like number"
        );
    }

    #[test]
    fn optional_icon_names_are_all_or_nothing_and_integral_sizes_are_exact() {
        let value: Value = serde_json::from_str(
            r#"{"fileSize":9223372036854775807,"fileIconNames":["good",false]}"#,
        )
        .unwrap();
        assert_eq!(integer(&value["fileSize"]), i64::MAX);
        assert!(string_list(&value, "fileIconNames").is_empty());
        assert_eq!(integer(&serde_json::json!(1.5)), 0);
    }
}
