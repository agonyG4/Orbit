//! Runtime root selection and capability policy.
use crate::directory_index_ffi::ExplorerDirectoryKey;
use std::{ffi::c_void, ptr};

const FILES: &[&str] = &[
    "Apps/Explorer/Main.qml",
    "Apps/Explorer/qmldir",
    "Apps/Explorer/Theme.qml",
    "Apps/Explorer/AppState.qml",
    "Apps/Explorer/components/layout/Sidebar.qml",
    "Apps/Explorer/components/layout/Toolbar.qml",
    "Apps/Explorer/components/layout/PreviewPanel.qml",
    "Apps/Explorer/components/layout/StatusBar.qml",
    "Apps/Explorer/components/views/FileListView.qml",
    "Apps/Explorer/components/views/FileIconView.qml",
    "Apps/Explorer/components/common/NavButton.qml",
    "Apps/Explorer/components/common/FileContextMenu.qml",
    "Apps/Explorer/FileDialog.qml",
    "Apps/Explorer/PortalDialog.qml",
    "Astrea/Components/qmldir",
    "Astrea/Components/theme/Theme.qml",
    "Astrea/Components/theme/Borealis/qmldir",
    "Astrea/Components/theme/Borealis/Theme.qml",
    "Astrea/Components/theme/Borealis/State.qml",
    "Astrea/Components/theme/Borealis/Tokens.qml",
    "Astrea/Components/theme/Borealis/Shell.qml",
    "Astrea/Components/AppIcon.qml",
    "Astrea/Files/qmldir",
    "Astrea/Files/DragDropSupport.js",
    "Astrea/Files/ui/OperationProgressCard.qml",
    "Astrea/I18n/qmldir",
    "Astrea/I18n/I18n.qml",
    "Core/components/Theme.qml",
    "Core/components/qmldir",
    "Core/components/theme/Theme.qml",
    "Core/components/theme/Borealis/qmldir",
    "Core/components/theme/Borealis/Theme.qml",
    "Features/Files/DragDropSupport.js",
    "Features/Files/qmldir",
    "System/i18n/I18n.qml",
    "System/i18n/qmldir",
];

const DIRECTORIES: &[&str] = &[
    "Apps",
    "Apps/Explorer",
    "Apps/Explorer/components",
    "Apps/Explorer/components/common",
    "Apps/Explorer/components/layout",
    "Apps/Explorer/components/views",
    "Apps/Explorer/state",
    "Astrea",
    "Astrea/Components",
    "Astrea/Files",
    "Astrea/I18n",
    "Core",
    "Core/components",
    "Features",
    "Features/Files",
    "System",
    "System/i18n",
];

const FILE: u8 = 1;
const DIRECTORY: u8 = 2;
const EXECUTABLE: u8 = 3;

#[derive(Default)]
pub struct RuntimePaths {
    root: Vec<u16>,
    explorer_directory: Vec<u16>,
    main_qml: Vec<u16>,
    backend: Vec<u16>,
    launcher: Vec<u16>,
    imports: Vec<Vec<u16>>,
    diagnostics: Vec<Vec<u16>>,
}

fn units(text: &str) -> Vec<u16> {
    text.encode_utf16().collect()
}

pub(crate) fn is_qt_absolute_path(path: &[u16]) -> bool {
    matches!(path.first(), Some(&47) | Some(&58))
}

pub(crate) fn absolute_directory(path: &str, cwd: &str) -> String {
    let path = if path.is_empty() { "." } else { path };
    let path = if path.starts_with('/') {
        path.to_owned()
    } else {
        format!("{cwd}/{path}")
    };
    crate::mime_apps::clean_path(&path)
}

pub(crate) fn absolute_parent(path: &str, cwd: &str) -> String {
    let absolute = absolute_directory(path, cwd);
    if path.ends_with('/') {
        return absolute;
    }
    match absolute.rfind('/') {
        Some(0) => "/".into(),
        Some(index) => absolute[..index].into(),
        None => ".".into(),
    }
}

fn join(root: &[u16], relative: &str) -> Vec<u16> {
    let mut path = root.to_vec();
    if !path.ends_with(&[u16::from(b'/')]) {
        path.push(u16::from(b'/'));
    }
    path.extend(relative.encode_utf16());
    path
}

fn normalize_runtime_path(base: &[u16], relative: Option<&str>, cwd: &[u16]) -> Vec<u16> {
    let mut path = if let Some(relative) = relative {
        if base.is_empty() {
            units(relative)
        } else {
            join(base, relative)
        }
    } else {
        base.to_vec()
    };
    if path
        .iter()
        .all(|unit| char::from_u32(u32::from(*unit)).is_some_and(char::is_whitespace))
    {
        return Vec::new();
    }
    if path.first() != Some(&u16::from(b'/')) {
        let mut absolute = cwd.to_vec();
        if !absolute.ends_with(&[u16::from(b'/')]) {
            absolute.push(u16::from(b'/'));
        }
        absolute.extend(path);
        path = absolute;
    }
    // QFileInfo converts paths through the platform encoding, replacing
    // unpaired UTF-16 surrogates when constructing its absolute path.
    let platform_path: Vec<u16> = String::from_utf16_lossy(&path).encode_utf16().collect();
    crate::favorite_drag::normalize_path(&platform_path)
}

pub(crate) fn access_path(path: &str, mode: i32) -> bool {
    use std::os::unix::ffi::OsStrExt;
    let Ok(path) = std::ffi::CString::new(std::ffi::OsStr::new(path).as_bytes()) else {
        return false;
    };
    // SAFETY: the C string is NUL-terminated and remains live for the call.
    unsafe { libc::faccessat(libc::AT_FDCWD, path.as_ptr(), mode, libc::AT_EACCESS) == 0 }
}

pub(crate) fn executable_access(path: &[u16]) -> bool {
    access_path(&String::from_utf16_lossy(path), libc::X_OK)
}

fn probe_runtime_path(path: &[u16], kind: u8) -> bool {
    let name = String::from_utf16_lossy(path);
    let path_on_disk = std::path::Path::new(&name);
    let Ok(metadata) = std::fs::metadata(path_on_disk) else {
        return false;
    };
    match kind {
        FILE => metadata.is_file(),
        DIRECTORY => metadata.is_dir(),
        EXECUTABLE if metadata.is_file() => executable_access(path),
        _ => false,
    }
}

fn candidate(
    paths: &mut RuntimePaths,
    root: &[u16],
    origin: &str,
    probe: &mut impl FnMut(&[u16], u8) -> bool,
) -> bool {
    if root.is_empty() {
        paths.diagnostics.push(units(&format!("{origin} is empty")));
        return false;
    }
    let missing: Vec<_> = FILES
        .iter()
        .map(|path| (*path, FILE))
        .chain(DIRECTORIES.iter().map(|path| (*path, DIRECTORY)))
        .filter_map(|(path, kind)| (!probe(&join(root, path), kind)).then_some(path))
        .collect();
    if !missing.is_empty() {
        let mut diagnostic = units(&format!("{origin} rejected at "));
        diagnostic.extend_from_slice(root);
        diagnostic.extend(format!("; missing: {}", missing.join(", ")).encode_utf16());
        paths.diagnostics.push(diagnostic);
        return false;
    }

    paths.root = root.to_vec();
    paths.explorer_directory = join(root, "Apps/Explorer");
    paths.main_qml = join(root, "Apps/Explorer/Main.qml");
    paths.imports = std::iter::once(root.to_vec())
        .chain(["Apps", "Core", "Features", "System"].map(|name| join(root, name)))
        .collect();

    paths.backend = [
        "Core/bridge/apps/explorer_backend",
        "Core/bridge/explorer_backend",
    ]
    .into_iter()
    .map(|path| join(root, path))
    .find(|path| probe(path, EXECUTABLE))
    .unwrap_or_default();
    let launcher = join(root, "bin/astrea-launch");
    if probe(&launcher, EXECUTABLE) {
        paths.launcher = launcher;
    }
    for (available, name) in [
        (!paths.backend.is_empty(), "Explorer backend"),
        (!paths.launcher.is_empty(), "astrea-launch"),
    ] {
        if !available {
            paths.diagnostics.push(units(&format!(
                "{origin} accepted resource root but missing executable {name}"
            )));
        }
    }
    true
}

fn resolve(
    explicit: Option<(&[u16], &[u16])>,
    prefix: &[u16],
    development: &[u16],
    user: &[u16],
    mut probe: impl FnMut(&[u16], u8) -> bool,
) -> RuntimePaths {
    let mut paths = RuntimePaths::default();
    if let Some((root, supplied)) = explicit {
        if !candidate(&mut paths, root, "ASTREA_ROOT", &mut probe) {
            let mut diagnostic = units("ASTREA_ROOT was explicitly supplied and is invalid: ");
            if supplied.is_empty() {
                diagnostic.extend("<empty>".encode_utf16());
            } else {
                diagnostic.extend_from_slice(supplied);
            }
            paths.diagnostics.push(diagnostic);
        }
        return paths;
    }
    if candidate(
        &mut paths,
        prefix,
        "installed prefix Astrea root",
        &mut probe,
    ) || (!development.is_empty()
        && candidate(
            &mut paths,
            development,
            "configured development Astrea root",
            &mut probe,
        ))
        || candidate(&mut paths, user, "installed Astrea root", &mut probe)
    {
        return paths;
    }
    paths
        .diagnostics
        .push(units("no valid Astrea runtime root found"));
    paths
}

fn prepare_and_resolve(
    explicit_set: bool,
    supplied: &[u16],
    executable: &[u16],
    development: &[u16],
    home: &[u16],
    mut normalize: impl FnMut(&[u16], Option<&str>) -> Vec<u16>,
    probe: impl FnMut(&[u16], u8) -> bool,
) -> RuntimePaths {
    let explicit = normalize(supplied, None);
    if explicit_set {
        return resolve(Some((&explicit, supplied)), &[], &[], &[], probe);
    }
    let prefix = normalize(executable, Some("../share/Astrea"));
    let development = normalize(development, None);
    let user = normalize(home, Some(".local/share/Astrea"));
    resolve(None, &prefix, &development, &user, probe)
}

fn view(path: &[u16]) -> ExplorerDirectoryKey {
    ExplorerDirectoryKey {
        data: path.as_ptr(),
        len: path.len(),
    }
}

#[repr(C)]
pub struct RuntimeInput {
    explicit_set: bool,
    supplied: ExplorerDirectoryKey,
    executable: ExplorerDirectoryKey,
    development: ExplorerDirectoryKey,
    home: ExplorerDirectoryKey,
}

#[repr(C)]
pub struct RuntimeView {
    root: ExplorerDirectoryKey,
    explorer_directory: ExplorerDirectoryKey,
    main_qml: ExplorerDirectoryKey,
    backend: ExplorerDirectoryKey,
    launcher: ExplorerDirectoryKey,
    import_count: usize,
    diagnostic_count: usize,
    valid: bool,
    backend_available: bool,
    launch_available: bool,
    normal_ready: bool,
    portal_ready: bool,
}

type Probe = unsafe extern "C" fn(*mut c_void, ExplorerDirectoryKey, u8) -> bool;
/// # Safety
/// Input ranges must be readable. The callback runs synchronously and must not
/// retain borrowed paths or unwind.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_runtime_resolve(
    input: *const RuntimeInput,
    probe: Option<Probe>,
    context: *mut c_void,
) -> *mut RuntimePaths {
    let Some(input) = (unsafe { input.as_ref() }) else {
        return ptr::null_mut();
    };
    let paths = unsafe {
        (
            input.supplied.units(),
            input.executable.units(),
            input.development.units(),
            input.home.units(),
        )
    };
    let (Ok(supplied), Ok(executable), Ok(development), Ok(home)) = paths else {
        return ptr::null_mut();
    };
    let cwd = std::env::current_dir()
        .ok()
        .map(|path| units(&path.to_string_lossy()))
        .unwrap_or_default();
    Box::into_raw(Box::new(prepare_and_resolve(
        input.explicit_set,
        supplied,
        executable,
        development,
        home,
        |base, relative| normalize_runtime_path(base, relative, &cwd),
        |path, kind| match probe {
            Some(probe) => unsafe { probe(context, view(path), kind) },
            None => probe_runtime_path(path, kind),
        },
    )))
}

/// # Safety
/// Paths must be live; views borrow until free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_runtime_view(paths: *const RuntimePaths) -> RuntimeView {
    let paths = unsafe { &*paths };
    let backend = !paths.backend.is_empty();
    let launcher = !paths.launcher.is_empty();
    RuntimeView {
        root: view(&paths.root),
        explorer_directory: view(&paths.explorer_directory),
        main_qml: view(&paths.main_qml),
        backend: view(&paths.backend),
        launcher: view(&paths.launcher),
        import_count: paths.imports.len(),
        diagnostic_count: paths.diagnostics.len(),
        valid: !paths.root.is_empty(),
        backend_available: backend,
        launch_available: launcher,
        normal_ready: backend && launcher,
        portal_ready: backend,
    }
}

/// # Safety
/// Paths must be live; the returned string borrows until free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_runtime_list_item(
    paths: *const RuntimePaths,
    diagnostic: bool,
    index: usize,
) -> ExplorerDirectoryKey {
    let paths = unsafe { &*paths };
    let values = if diagnostic {
        &paths.diagnostics
    } else {
        &paths.imports
    };
    values.get(index).map_or(view(&[]), |value| view(value))
}

/// # Safety
/// Pointer must be a live allocation returned by the resolver, consumed once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_runtime_free(paths: *mut RuntimePaths) {
    drop(unsafe { Box::from_raw(paths) });
}

const STARTUP_NORMAL: u8 = 0;
const STARTUP_BOOTSTRAP: u8 = 1;
const STARTUP_PORTAL: u8 = 2;

#[repr(C)]
pub struct RuntimeStartupPlan {
    mode: u8,
    standalone_test: bool,
    require_runtime: bool,
    prime_navigation: bool,
}

/// Select the startup mode before any Qt engine or services are created.
#[unsafe(no_mangle)]
pub extern "C" fn explorer_runtime_startup_plan(
    bootstrap: bool,
    portal: bool,
    self_test: bool,
) -> RuntimeStartupPlan {
    let standalone_test = bootstrap && self_test;
    RuntimeStartupPlan {
        mode: if standalone_test {
            STARTUP_BOOTSTRAP
        } else if portal {
            STARTUP_PORTAL
        } else if bootstrap {
            STARTUP_BOOTSTRAP
        } else {
            STARTUP_NORMAL
        },
        standalone_test,
        require_runtime: !bootstrap,
        prime_navigation: !portal && !bootstrap,
    }
}

/// Return 0 for the explicit override, 1 for the saved folder, or 2 for home.
#[unsafe(no_mangle)]
pub extern "C" fn explorer_runtime_start_folder(has_override: bool, has_saved: bool) -> u8 {
    match (has_override, has_saved) {
        (true, _) => 0,
        (false, true) => 1,
        _ => 2,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn preparation_uses_platform_normalization_for_each_fallback() {
        let mut calls = Vec::new();
        let paths = prepare_and_resolve(
            false,
            &[],
            &units("bin"),
            &units("dev"),
            &units("home"),
            |base, relative| {
                calls.push((String::from_utf16_lossy(base), relative.map(str::to_owned)));
                units(&format!("/normalized/{}", calls.len()))
            },
            |path, kind| path.starts_with(&units("/normalized/3/")) && kind != EXECUTABLE,
        );
        assert_eq!(
            calls,
            vec![
                ("".into(), None),
                ("bin".into(), Some("../share/Astrea".into())),
                ("dev".into(), None),
                ("home".into(), Some(".local/share/Astrea".into())),
            ]
        );
        assert_eq!(paths.root, units("/normalized/3"));
    }

    #[test]
    fn explicit_preparation_does_not_normalize_fallbacks() {
        let mut calls = 0;
        let paths = prepare_and_resolve(
            true,
            &units(" relative "),
            &units("bin"),
            &units("dev"),
            &units("home"),
            |base, relative| {
                calls += 1;
                assert_eq!(base, units(" relative "));
                assert!(relative.is_none());
                units("/absolute")
            },
            |_, kind| kind != EXECUTABLE,
        );
        assert_eq!(calls, 1);
        assert_eq!(paths.root, units("/absolute"));
    }

    #[test]
    fn explicit_bootstrap_self_test_wins_over_portal_mode() {
        let standalone = explorer_runtime_startup_plan(true, true, true);
        assert_eq!(standalone.mode, STARTUP_BOOTSTRAP);
        assert!(standalone.standalone_test);
        assert!(!standalone.require_runtime);
        assert!(!standalone.prime_navigation);

        let normal_portal = explorer_runtime_startup_plan(false, true, true);
        assert_eq!(normal_portal.mode, STARTUP_PORTAL);
        assert!(normal_portal.require_runtime);
        assert!(!normal_portal.standalone_test);
    }

    #[test]
    fn valid_resources_win_even_if_a_later_root_has_executables() {
        let paths = resolve(
            None,
            &units("/prefix"),
            &units("/dev"),
            &units("/user"),
            |path, kind| {
                assert!(path.starts_with(&units("/prefix/")));
                kind != EXECUTABLE
            },
        );
        assert_eq!(paths.root, units("/prefix"));
        assert!(paths.backend.is_empty());
        assert!(paths.launcher.is_empty());
        assert_eq!(paths.diagnostics.len(), 2);
    }

    #[test]
    fn invalid_explicit_root_never_probes_fallbacks() {
        let paths = resolve(
            Some((&units("/bad"), &units("/bad"))),
            &units("/prefix"),
            &units("/dev"),
            &units("/user"),
            |path, _| {
                assert!(path.starts_with(&units("/bad/")));
                false
            },
        );
        assert!(paths.root.is_empty());
        assert_eq!(
            paths.diagnostics.last().unwrap(),
            &units("ASTREA_ROOT was explicitly supplied and is invalid: /bad")
        );
    }
}
