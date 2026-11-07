//! Utility operation identities and argument layout.
use crate::backend_protocol::{Arguments, owned, strings, view};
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
