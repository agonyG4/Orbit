//! Serialization for file transfers and naming for clipboard images.
use crate::backend_protocol::array;
use crate::{ExplorerCoreBytes, ExplorerCoreString, ExplorerCoreStringList};
use std::{ffi::c_void, ptr};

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

#[cfg(test)]
mod tests {
    use super::*;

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
