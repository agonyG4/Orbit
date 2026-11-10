//! Serialization for file transfers and naming for clipboard images.
use crate::backend_protocol::array;
use crate::directory_index_ffi::ExplorerDirectoryKey;
use crate::{ExplorerCoreBytes, ExplorerCoreString, ExplorerCoreStringList};
use std::{ffi::c_void, ptr};

pub struct ClipboardPaths {
    indices: Vec<usize>,
    text: Vec<u16>,
}

fn prepare_paths<'a>(paths: impl IntoIterator<Item = &'a [u16]>) -> ClipboardPaths {
    let mut result = ClipboardPaths {
        indices: Vec::new(),
        text: Vec::new(),
    };
    for (index, path) in paths.into_iter().enumerate() {
        if path.is_empty() {
            continue;
        }
        if !result.indices.is_empty() {
            result.text.push(u16::from(b'\n'));
        }
        result.indices.push(index);
        result.text.extend_from_slice(path);
    }
    result
}

/// # Safety
/// All descriptors and UTF-16 ranges are readable for the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_clipboard_paths_new(
    paths: *const ExplorerDirectoryKey,
    len: usize,
) -> *mut ClipboardPaths {
    std::panic::catch_unwind(|| {
        let paths = unsafe { array(paths, len) }?;
        let paths = paths
            .iter()
            .map(|key| unsafe { key.units() })
            .collect::<Result<Vec<_>, _>>()
            .ok()?;
        Some(Box::into_raw(Box::new(prepare_paths(paths))))
    })
    .ok()
    .flatten()
    .unwrap_or(ptr::null_mut())
}

/// # Safety
/// The plan must be live; returned ranges borrow from it until freed.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_clipboard_paths_view(
    plan: *const ClipboardPaths,
) -> ClipboardPathsView {
    let plan = unsafe { &*plan };
    ClipboardPathsView {
        indices: plan.indices.as_ptr(),
        len: plan.indices.len(),
        text: ExplorerDirectoryKey {
            data: plan.text.as_ptr(),
            len: plan.text.len(),
        },
    }
}

#[repr(C)]
pub struct ClipboardPathsView {
    indices: *const usize,
    len: usize,
    text: ExplorerDirectoryKey,
}

/// # Safety
/// The pointer is null or an owned plan and must only be freed once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_clipboard_paths_free(plan: *mut ClipboardPaths) {
    drop(unsafe { Box::from_raw(plan) });
}

fn uri_list<'a>(uris: impl IntoIterator<Item = &'a [u8]>) -> Vec<u8> {
    let mut bytes = Vec::new();
    for uri in uris {
        if !uri.is_empty() {
            bytes.extend_from_slice(uri);
            bytes.extend_from_slice(b"\r\n");
        }
    }
    bytes
}

fn image_name(mut exists: impl FnMut(&str) -> bool) -> Option<String> {
    let first = "pasted-image.png";
    if !exists(first) {
        return Some(first.into());
    }
    (2..=u64::MAX)
        .map(|index| format!("pasted-image {index}.png"))
        .find(|name| !exists(name))
}

fn save_image(directory: &str, encode: impl FnOnce() -> Option<Vec<u8>>) -> Result<String, i32> {
    let path = std::path::Path::new(if directory.is_empty() { "." } else { directory });
    if !path.is_dir() {
        std::fs::create_dir_all(path).map_err(|_| 1)?;
    }
    let name = image_name(|name| path.join(name).exists()).ok_or(2)?;
    let bytes = encode().ok_or(3)?;
    crate::recent::save_atomic_existing_parent(&path.join(&name), &bytes).map_err(|_| 3)?;
    Ok(name)
}

fn buffer(bytes: Vec<u8>) -> ExplorerCoreBytes {
    if bytes.is_empty() {
        return ExplorerCoreBytes {
            data: ptr::null_mut(),
            len: 0,
        };
    }
    let bytes = bytes.into_boxed_slice();
    let len = bytes.len();
    ExplorerCoreBytes {
        data: Box::into_raw(bytes).cast::<u8>(),
        len,
    }
}

type Exists = unsafe extern "C" fn(*mut c_void, ExplorerCoreString) -> bool;
type Encode = unsafe extern "C" fn(*mut c_void, *mut ExplorerCoreString) -> bool;

/// # Safety
/// Directory is readable UTF-8; encode synchronously returns a readable byte view;
/// output is writable and separate. On success it owns a filename to free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_clipboard_save_image(
    directory: ExplorerCoreString,
    encode: Option<Encode>,
    context: *mut c_void,
    out: *mut ExplorerCoreBytes,
) -> i32 {
    std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| {
        if out.is_null() {
            return 3;
        }
        // SAFETY: caller provides separate writable output.
        unsafe { *out = buffer(Vec::new()) };
        let Some(encode) = encode else {
            return 3;
        };
        // SAFETY: caller provides a readable directory view.
        let Some(directory) = (unsafe { array(directory.data, directory.len) }) else {
            return 3;
        };
        let Ok(directory) = std::str::from_utf8(directory) else {
            return 3;
        };
        let result = save_image(directory, || {
            let mut data = ExplorerCoreString {
                data: ptr::null(),
                len: 0,
            };
            // SAFETY: caller guarantees the callback and returned view are live.
            if !unsafe { encode(context, &mut data) } {
                return None;
            }
            unsafe { array(data.data, data.len) }.map(|bytes| bytes.to_vec())
        });
        match result {
            Ok(name) => {
                // SAFETY: output belongs to the caller.
                unsafe { *out = buffer(name.into_bytes()) };
                0
            }
            Err(error) => error,
        }
    }))
    .unwrap_or(3)
}

/// # Safety
/// The input descriptors and encoded URL ranges must be readable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_clipboard_uri_list(
    input: ExplorerCoreStringList,
) -> ExplorerCoreBytes {
    let Some(input) = (unsafe { array(input.items, input.len) }) else {
        return buffer(Vec::new());
    };
    buffer(uri_list(
        input
            .iter()
            .filter_map(|uri| unsafe { array(uri.data, uri.len) }),
    ))
}

/// # Safety
/// The probe runs synchronously and must not unwind or retain the string view.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_clipboard_image_name(
    exists: Option<Exists>,
    context: *mut c_void,
) -> ExplorerCoreBytes {
    let Some(exists) = exists else {
        return buffer(Vec::new());
    };
    buffer(
        image_name(|name| unsafe {
            exists(
                context,
                ExplorerCoreString {
                    data: name.as_ptr(),
                    len: name.len(),
                },
            )
        })
        .map_or_else(Vec::new, String::into_bytes),
    )
}

type Decode = unsafe extern "C" fn(*mut c_void, usize) -> bool;

fn try_image_formats<'a>(
    formats: impl IntoIterator<Item = &'a [u8]>,
    mut decode: impl FnMut(usize) -> bool,
) -> bool {
    formats
        .into_iter()
        .enumerate()
        .any(|(index, format)| format.starts_with(b"image/") && decode(index))
}

/// # Safety
/// Format descriptors and byte ranges are readable; the synchronous callback
/// must not modify them, retain a reference, or unwind.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_clipboard_decode_image(
    formats: ExplorerCoreStringList,
    decode: Decode,
    context: *mut c_void,
) -> bool {
    let Some(formats) = (unsafe { array(formats.items, formats.len) }) else {
        return false;
    };
    // Keep indices stable even if a descriptor has no readable format name.
    let names = formats
        .iter()
        .map(|format| unsafe { array(format.data, format.len).unwrap_or_default() });
    try_image_formats(names, |index| unsafe { decode(context, index) })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn file_paths_preserve_exact_utf16_order_duplicates_and_newlines() {
        let a = [b'/' as u16, 0xd800, 0, b'\n' as u16];
        let b = [b' ' as u16];
        let plan = prepare_paths([&[][..], &a, &b, &a, &[]]);
        assert_eq!(plan.indices, [1, 2, 3]);
        assert_eq!(plan.text, [&a[..], &[10], &b, &[10], &a].concat());
        assert!(prepare_paths([&[][..]]).indices.is_empty());
    }

    #[test]
    fn saves_encoded_images_in_first_available_name() {
        let root = tempfile::tempdir().unwrap();
        let directory = root.path().join("nested/images");
        let directory = directory.to_str().unwrap();
        let first = save_image(directory, || Some(b"first".to_vec())).unwrap();
        let second = save_image(directory, || Some(b"second".to_vec())).unwrap();
        assert_eq!(first, "pasted-image.png");
        assert_eq!(second, "pasted-image 2.png");
        assert_eq!(
            std::fs::read(std::path::Path::new(directory).join(first)).unwrap(),
            b"first"
        );
        assert_eq!(
            std::fs::read(std::path::Path::new(directory).join(second)).unwrap(),
            b"second"
        );
    }

    #[test]
    fn failed_image_encoding_leaves_no_partial_file() {
        let root = tempfile::tempdir().unwrap();
        let directory = root.path().join("images");
        assert_eq!(save_image(directory.to_str().unwrap(), || None), Err(3));
        assert!(directory.is_dir());
        assert_eq!(std::fs::read_dir(directory).unwrap().count(), 0);
    }

    #[test]
    fn clipboard_tries_only_images_in_order_and_stops_at_first_decode() {
        let formats: [&[u8]; 4] = [b"text/plain", b"image/png", b"image/jpeg", b"image/gif"];
        let mut attempted = Vec::new();
        assert!(try_image_formats(formats, |index| {
            attempted.push(index);
            index == 2
        }));
        assert_eq!(attempted, [1, 2]);
    }

    #[test]
    fn keeps_uri_order_duplicates_and_required_line_endings() {
        let urls: [&[u8]; 4] = [b"file:///a%20b", b"", b"file:///c", b"file:///a%20b"];
        assert_eq!(
            uri_list(urls),
            b"file:///a%20b\r\nfile:///c\r\nfile:///a%20b\r\n"
        );
    }

    #[test]
    fn chooses_the_first_available_name_even_when_higher_suffixes_exist() {
        assert_eq!(image_name(|_| false).as_deref(), Some("pasted-image.png"));
        let taken = [
            "pasted-image.png",
            "pasted-image 2.png",
            "pasted-image 4.png",
        ];
        assert_eq!(
            image_name(|name| taken.contains(&name)).as_deref(),
            Some("pasted-image 3.png")
        );
    }
}
