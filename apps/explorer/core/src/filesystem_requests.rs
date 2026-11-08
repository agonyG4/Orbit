//! Utility operation identities and argument layout.
use crate::backend_protocol::{Arguments, array, owned, strings, view};
use crate::{ExplorerCoreString, ExplorerCoreStringList};
use std::ptr;

fn operation(kind: u8) -> Option<&'static str> {
    Some(match kind {
        1 => "create-folder",
        2 => "rename",
        3 => "suggest-dirs",
        4 => "which",
        5 => "properties",
        6 => "create-desktop-shortcut",
        7 => "network-mount-probe",
        8 => "install-appimage",
        9 => "network-mount",
        10 => "trash",
        11 => "restore-trash",
        12 => "empty-trash",
        13 => "delete-permanently",
        _ => return None,
    })
}

#[unsafe(no_mangle)]
pub extern "C" fn explorer_filesystem_operation(kind: u8) -> ExplorerCoreString {
    view(operation(kind).unwrap_or_default().as_bytes())
}

/// # Safety
/// The descriptors and their UTF-8 ranges must be readable during the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_filesystem_arguments(
    kind: u8,
    fixed: ExplorerCoreStringList,
    paths: ExplorerCoreStringList,
    metadata: ExplorerCoreStringList,
) -> *mut Arguments {
    let (Some(_), Some(fixed), Some(paths), Some(metadata)) = (
        operation(kind),
        unsafe { strings(&fixed) },
        unsafe { strings(&paths) },
        unsafe { strings(&metadata) },
    ) else {
        return ptr::null_mut();
    };
    let mut args: Vec<String> = fixed.into_iter().chain(paths).map(str::to_owned).collect();
    if kind == 13 && !metadata.is_empty() {
        args.push("--metadata".to_owned());
        args.extend(metadata.into_iter().map(str::to_owned));
    }
    owned(Some(Arguments(args)))
}

#[repr(C)]
pub struct NetworkAddress {
    prefix: ExplorerCoreString,
    address: ExplorerCoreString,
}

/// # Safety
/// Input must be a readable byte range and outlive the returned view.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_network_address(input: ExplorerCoreString) -> NetworkAddress {
    let address = unsafe { array(input.data, input.len) }
        .and_then(|bytes| str::from_utf8(bytes).ok())
        .unwrap_or_default()
        // Preserve the ECMAScript trim used by the original QML entry point.
        .trim_matches(|c: char| (c.is_whitespace() && c != '\u{85}') || c == '\u{feff}');
    let prefix = if address.is_empty() || address.contains("://") {
        ""
    } else {
        "smb://"
    };
    NetworkAddress {
        prefix: view(prefix.as_bytes()),
        address: view(address.as_bytes()),
    }
}

#[repr(C)]
#[derive(Default)]
pub struct NetworkRequests {
    probe: u64,
    mount: u64,
}

/// # Safety
/// State must be null or exclusively borrowed for this call. Operation bytes
/// must be readable for the call and must not alias the state.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_network_complete(
    state: *mut NetworkRequests,
    id: u64,
    operation: ExplorerCoreString,
    ok: bool,
    mount_count: f64,
) -> u8 {
    let (Some(state), Some(operation)) = (unsafe { state.as_mut() }, unsafe {
        array(operation.data, operation.len)
    }) else {
        return 0;
    };
    if id == 0 {
        return 0;
    }
    match operation {
        b"network-mount-probe" if id == state.probe => {
            state.probe = 0;
            if ok && mount_count > 0.0 { 2 } else { 1 }
        }
        b"network-mount" if id == state.mount => {
            state.mount = 0;
            if ok { 3 } else { 4 }
        }
        _ => 0,
    }
}
