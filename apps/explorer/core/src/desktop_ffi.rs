//! Owned desktop/XDG snapshots shared synchronously with Qt adapters.
#![deny(unsafe_op_in_unsafe_fn)]
use crate::desktop::{self, DesktopApplication};
use crate::mime_apps::{self, XdgPaths};
use crate::{
    ExplorerCoreBytes, ExplorerCoreString, ExplorerCoreStringList, ExplorerCoreUtf16String,
};
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::{ptr, slice, str};
const OK: i32 = 0;
const INVALID: i32 = 1;
const PANIC: i32 = 2;
#[repr(C)]
pub struct ExplorerDesktopApplication {
    pub id: ExplorerCoreString,
    pub name: ExplorerCoreString,
    pub icon: ExplorerCoreString,
    pub path: ExplorerCoreString,
    pub exec: ExplorerCoreString,
    pub kind: ExplorerCoreString,
    pub mime_types: ExplorerCoreStringList,
    pub hidden: bool,
    pub no_display: bool,
}
#[repr(C)]
pub struct ExplorerXdgPaths {
    pub home: ExplorerCoreString,
    pub config_home: ExplorerCoreString,
    pub data_home: ExplorerCoreString,
    pub state_home: ExplorerCoreString,
    pub cache_home: ExplorerCoreString,
    pub current_desktop: ExplorerCoreString,
    pub config_dirs: ExplorerCoreStringList,
    pub data_dirs: ExplorerCoreStringList,
}
#[repr(C)]
pub struct ExplorerDesktopApplicationList {
    pub items: *const ExplorerDesktopApplication,
    pub len: usize,
}
pub struct ExplorerMimePathSelection(mime_apps::MimePathSelection);
#[repr(C)]
pub struct ExplorerDesktopStringList {
    pub values: ExplorerCoreStringList,
    pub desktop_specific: *const bool,
}
pub struct ExplorerDesktopCatalog {
    applications: Vec<DesktopApplication>,
    original_ids: Vec<String>,
    _mime_views: Vec<Vec<ExplorerCoreString>>,
    views: Vec<ExplorerDesktopApplication>,
}
/// Request lifecycle state for the asynchronous Qt catalog adapter.
pub struct ExplorerDesktopDiscovery {
    generation: u64,
    ready: bool,
}
impl ExplorerDesktopCatalog {
    pub(crate) fn resolve(&self, id: &str, roots: &[String]) -> DesktopApplication {
        desktop::resolve(id, &self.applications, roots)
    }
}
pub struct ExplorerDesktopStrings {
    _values: Vec<String>,
    views: Vec<ExplorerCoreString>,
    flags: Vec<bool>,
}
pub struct ExplorerXdgSnapshot {
    paths: XdgPaths,
    config_dirs: Vec<ExplorerCoreString>,
    data_dirs: Vec<ExplorerCoreString>,
}
fn status(f: impl FnOnce() -> Result<(), i32>) -> i32 {
    match catch_unwind(AssertUnwindSafe(f)) {
        Ok(Ok(())) => OK,
        Ok(Err(code)) => code,
        Err(_) => PANIC,
    }
}
fn view(s: &str) -> ExplorerCoreString {
    ExplorerCoreString {
        data: s.as_ptr(),
        len: s.len(),
    }
}
fn views(values: &[String]) -> Vec<ExplorerCoreString> {
    values.iter().map(|v| view(v)).collect()
}
fn list(values: &[ExplorerCoreString]) -> ExplorerCoreStringList {
    ExplorerCoreStringList {
        items: values.as_ptr(),
        len: values.len(),
    }
}
unsafe fn array<'a, T>(data: *const T, count: usize) -> Result<&'a [T], i32> {
    if count > isize::MAX as usize / size_of::<T>() || (data.is_null() && count != 0) {
        return Err(INVALID);
    }
    if count == 0 {
        Ok(&[])
    } else {
        // SAFETY: export contracts require live readable aligned arrays.
        Ok(unsafe { slice::from_raw_parts(data, count) })
    }
}
unsafe fn text(value: &ExplorerCoreString) -> Result<String, i32> {
    // SAFETY: caller provides the borrowed readable byte range.
    str::from_utf8(unsafe { array(value.data, value.len) }?)
        .map(str::to_owned)
        .map_err(|_| INVALID)
}
pub(crate) unsafe fn strings(value: &ExplorerCoreStringList) -> Result<Vec<String>, i32> {
    // SAFETY: caller provides all descriptors and each byte range.
    unsafe { array(value.items, value.len) }?
        .iter()
        .map(|v| unsafe { text(v) })
        .collect()
}
unsafe fn application(value: &ExplorerDesktopApplication) -> Result<DesktopApplication, i32> {
    // SAFETY: exports require all descriptors/strings in the supplied record.
    unsafe {
        Ok(DesktopApplication {
            id: text(&value.id)?,
            name: text(&value.name)?,
            icon: text(&value.icon)?,
            path: text(&value.path)?,
            exec: text(&value.exec)?,
            kind: text(&value.kind)?,
            mime_types: strings(&value.mime_types)?,
            hidden: value.hidden,
            no_display: value.no_display,
        })
    }
}
unsafe fn xdg(value: &ExplorerXdgPaths) -> Result<XdgPaths, i32> {
    // SAFETY: same borrowed descriptor contract for XDG fields.
    unsafe {
        Ok(XdgPaths {
            home: text(&value.home)?,
            config_home: text(&value.config_home)?,
            data_home: text(&value.data_home)?,
            state_home: text(&value.state_home)?,
            cache_home: text(&value.cache_home)?,
            current_desktop: text(&value.current_desktop)?,
            config_dirs: strings(&value.config_dirs)?,
            data_dirs: strings(&value.data_dirs)?,
        })
    }
}
fn catalog(applications: Vec<DesktopApplication>) -> Box<ExplorerDesktopCatalog> {
    let original_ids: Vec<_> = applications.iter().map(|a| a.id.clone()).collect();
    let mime_views: Vec<_> = applications.iter().map(|a| views(&a.mime_types)).collect();
    let views = applications
        .iter()
        .zip(&mime_views)
        .zip(&original_ids)
        .map(|((a, mime), original_id)| ExplorerDesktopApplication {
            id: view(original_id),
            name: view(&a.name),
            icon: view(&a.icon),
            path: view(&a.path),
            exec: view(&a.exec),
            kind: view(&a.kind),
            mime_types: list(mime),
            hidden: a.hidden,
            no_display: a.no_display,
        })
        .collect();
    Box::new(ExplorerDesktopCatalog {
        applications,
        original_ids,
        _mime_views: mime_views,
        views,
    })
}

/// # Safety
/// Returns an owned state handle; free it exactly once after all calls finish.
#[unsafe(no_mangle)]
pub extern "C" fn explorer_desktop_discovery_new() -> *mut ExplorerDesktopDiscovery {
    catch_unwind(|| {
        Box::into_raw(Box::new(ExplorerDesktopDiscovery {
            generation: 0,
            ready: false,
        }))
    })
    .unwrap_or(ptr::null_mut())
}

/// # Safety
/// Null or a live state handle freed exactly once after all calls finish.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_desktop_discovery_free(state: *mut ExplorerDesktopDiscovery) {
    if !state.is_null() {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            // SAFETY: ownership transfers back exactly once.
            drop(unsafe { Box::from_raw(state) });
        }));
    }
}

/// # Safety
/// Live exclusive state and a separate writable generation output are required.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_desktop_discovery_request(
    state: *mut ExplorerDesktopDiscovery,
    thread_running: bool,
    accepted: *mut bool,
    generation: *mut u64,
) -> i32 {
    status(|| {
        if state.is_null() || accepted.is_null() || generation.is_null() {
            return Err(INVALID);
        }
        // SAFETY: caller provides the exclusive state and separate outputs.
        unsafe {
            let state = &mut *state;
            *accepted = false;
            *generation = state.generation;
            if !state.ready && !thread_running {
                state.generation = state.generation.wrapping_add(1);
                *generation = state.generation;
                *accepted = true;
            }
        }
        Ok(())
    })
}

/// # Safety
/// Live exclusive state and separate writable output are required.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_desktop_discovery_accept(
    state: *mut ExplorerDesktopDiscovery,
    generation: u64,
    accepted: *mut bool,
) -> i32 {
    status(|| {
        if state.is_null() || accepted.is_null() {
            return Err(INVALID);
        }
        // SAFETY: caller provides the exclusive state and separate output.
        unsafe {
            let state = &mut *state;
            *accepted = generation == state.generation;
            if *accepted {
                state.ready = true;
            }
        }
        Ok(())
    })
}

/// # Safety
/// Null or live shared state with no concurrent mutation/free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_desktop_discovery_ready(
    state: *const ExplorerDesktopDiscovery,
) -> bool {
    !state.is_null() && unsafe { (*state).ready }
}
fn string_snapshot(values: Vec<(String, bool)>) -> Box<ExplorerDesktopStrings> {
    let (values, flags): (Vec<_>, Vec<_>) = values.into_iter().unzip();
    let views = views(&values);
    Box::new(ExplorerDesktopStrings {
        _values: values,
        views,
        flags,
    })
}
unsafe fn output<T>(out: *mut *mut T, value: Box<T>) -> Result<(), i32> {
    if out.is_null() {
        return Err(INVALID);
    }
    // SAFETY: each export requires writable nonoverlapping output.
    unsafe { *out = Box::into_raw(value) };
    Ok(())
}
unsafe fn bytes(out: *mut ExplorerCoreBytes, value: String) -> Result<(), i32> {
    if out.is_null() {
        return Err(INVALID);
    }
    let value = value.into_bytes().into_boxed_slice();
    let len = value.len();
    let data = Box::into_raw(value).cast::<u8>();
    // SAFETY: caller owns writable output; bytes freed through explorer_core_bytes_free.
    unsafe { *out = ExplorerCoreBytes { data, len } };
    Ok(())
}

/// # Safety
/// All input records/ranges must be readable, and out writable. See desktop_core.h.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_desktop_catalog_import(
    items: *const ExplorerDesktopApplication,
    count: usize,
    lookup_keys: ExplorerCoreStringList,
    out: *mut *mut ExplorerDesktopCatalog,
) -> i32 {
    status(|| {
        // SAFETY: caller supplies full record array and nested ranges.
        let applications = unsafe { array(items, count) }?
            .iter()
            .map(|v| unsafe { application(v) })
            .collect::<Result<Vec<_>, _>>()?;
        // SAFETY: optional keys follow the same readable string contract.
        let keys = unsafe { strings(&lookup_keys) }?;
        if !keys.is_empty() && keys.len() != applications.len() {
            return Err(INVALID);
        }
        let mut snapshot = catalog(applications);
        for (application, key) in snapshot.applications.iter_mut().zip(keys) {
            application.id = key;
        }
        // SAFETY: output pointer is required writable by caller.
        unsafe { output(out, snapshot) }
    })
}
/// # Safety
/// Roots/ranges readable, output writable, all nonoverlapping.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_desktop_build(
    roots: ExplorerCoreStringList,
    out: *mut *mut ExplorerDesktopCatalog,
) -> i32 {
    status(|| {
        // SAFETY: root strings are readable throughout this call.
        let roots = unsafe { strings(&roots) }?;
        // SAFETY: caller supplies writable output.
        unsafe { output(out, catalog(desktop::build_catalog(&roots))) }
    })
}
/// # Safety
/// Path/roots readable, out writable, all nonoverlapping.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_desktop_read(
    path: ExplorerCoreString,
    roots: ExplorerCoreStringList,
    out: *mut *mut ExplorerDesktopCatalog,
) -> i32 {
    status(|| {
        // SAFETY: copy borrowed inputs before allocation.
        let (path, roots) = unsafe { (text(&path)?, strings(&roots)?) };
        // SAFETY: caller supplies writable output.
        unsafe { output(out, catalog(vec![desktop::read_desktop(&path, &roots)])) }
    })
}
/// # Safety
/// Catalog live/read-only, all ranges readable and output writable/nonoverlapping.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_desktop_resolve(
    id: ExplorerCoreString,
    input: *const ExplorerDesktopCatalog,
    roots: ExplorerCoreStringList,
    out: *mut *mut ExplorerDesktopCatalog,
) -> i32 {
    status(|| {
        if input.is_null() {
            return Err(INVALID);
        }
        // SAFETY: caller guarantees inputs and live catalog for call duration.
        let (id, roots) = unsafe { (text(&id)?, strings(&roots)?) };
        // SAFETY: catalog is immutable and alive for the entire call.
        let input = unsafe { &*input };
        let mut resolved = input.resolve(&id, &roots);
        if let Some(index) = input
            .applications
            .iter()
            .position(|a| a.id == resolved.id && a.path == resolved.path)
        {
            resolved.id = input.original_ids[index].clone();
        }
        // SAFETY: output is separate and writable.
        unsafe { output(out, catalog(vec![resolved])) }
    })
}
/// # Safety
/// Catalog must remain live until all returned views are finished being read.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_desktop_catalog_view(
    input: *const ExplorerDesktopCatalog,
) -> ExplorerDesktopApplicationList {
    if input.is_null() {
        return ExplorerDesktopApplicationList {
            items: ptr::null(),
            len: 0,
        };
    }
    // SAFETY: caller keeps snapshot alive and does not concurrently free it.
    let input = unsafe { &*input };
    ExplorerDesktopApplicationList {
        items: input.views.as_ptr(),
        len: input.views.len(),
    }
}
/// # Safety
/// Catalog must be null or a snapshot allocation freed exactly once.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_desktop_catalog_free(input: *mut ExplorerDesktopCatalog) {
    if !input.is_null() {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            // SAFETY: ownership transfers back exactly once.
            drop(unsafe { Box::from_raw(input) });
        }));
    }
}
/// # Safety
/// Readable strings and separate writable output required.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_desktop_usable(
    kind: ExplorerCoreString,
    exec: ExplorerCoreString,
    hidden: bool,
    out: *mut bool,
) -> i32 {
    status(|| {
        if out.is_null() {
            return Err(INVALID);
        }
        // SAFETY: caller provides input strings and writable output.
        let app = unsafe {
            DesktopApplication {
                kind: text(&kind)?,
                exec: text(&exec)?,
                hidden,
                ..Default::default()
            }
        };
        // SAFETY: output is separate and writable.
        unsafe { *out = app.usable() };
        Ok(())
    })
}
/// # Safety
/// Input readable and output writable; returned bytes require matching free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_desktop_normalize_id(
    value: ExplorerCoreString,
    out: *mut ExplorerCoreBytes,
) -> i32 {
    status(|| {
        // SAFETY: input/output guarantees are made by caller.
        unsafe { bytes(out, desktop::normalize_id(&text(&value)?)) }
    })
}
/// # Safety
/// Path/roots readable, output writable and separate.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_desktop_id_from_path(
    path: ExplorerCoreString,
    roots: ExplorerCoreStringList,
    out: *mut ExplorerCoreBytes,
) -> i32 {
    status(|| {
        // SAFETY: copy inputs, then transfer output bytes.
        unsafe { bytes(out, desktop::id_from_path(&text(&path)?, &strings(&roots)?)) }
    })
}
/// # Safety
/// Inputs readable for the call, out separate and writable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_xdg_environment(
    names: ExplorerCoreStringList,
    values: ExplorerCoreStringList,
    fallback: ExplorerCoreString,
    out: *mut *mut ExplorerXdgSnapshot,
) -> i32 {
    status(|| {
        // SAFETY: caller provides matching readable arrays and fallback string.
        let (names, values, fallback) =
            unsafe { (strings(&names)?, strings(&values)?, text(&fallback)?) };
        if names.len() != values.len() {
            return Err(INVALID);
        }
        let paths = mime_apps::from_environment(
            &names.into_iter().zip(values).collect::<Vec<_>>(),
            &fallback,
        );
        let result = Box::new(ExplorerXdgSnapshot {
            config_dirs: views(&paths.config_dirs),
            data_dirs: views(&paths.data_dirs),
            paths,
        });
        // SAFETY: caller supplies writable output.
        unsafe { output(out, result) }
    })
}
/// # Safety
/// Snapshot live while reading borrowed view; no concurrent destruction.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_xdg_view(input: *const ExplorerXdgSnapshot) -> ExplorerXdgPaths {
    // Null is represented as an empty view; no allocation/operation can panic here.
    if input.is_null() {
        return ExplorerXdgPaths {
            home: view(""),
            config_home: view(""),
            data_home: view(""),
            state_home: view(""),
            cache_home: view(""),
            current_desktop: view(""),
            config_dirs: list(&[]),
            data_dirs: list(&[]),
        };
    }
    // SAFETY: caller keeps snapshot alive.
    let input = unsafe { &*input };
    let p = &input.paths;
    ExplorerXdgPaths {
        home: view(&p.home),
        config_home: view(&p.config_home),
        data_home: view(&p.data_home),
        state_home: view(&p.state_home),
        cache_home: view(&p.cache_home),
        current_desktop: view(&p.current_desktop),
        config_dirs: list(&input.config_dirs),
        data_dirs: list(&input.data_dirs),
    }
}
/// # Safety
/// Snapshot null or allocation freed exactly once, after readers finish.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_xdg_free(input: *mut ExplorerXdgSnapshot) {
    if !input.is_null() {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            // SAFETY: ownership returns exactly once.
            drop(unsafe { Box::from_raw(input) });
        }));
    }
}
/// # Safety
/// XDG fields readable, output writable/nonoverlapping.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_xdg_expand(
    paths: ExplorerXdgPaths,
    operation: i32,
    out: *mut *mut ExplorerDesktopStrings,
) -> i32 {
    status(|| {
        // SAFETY: supplied descriptor ranges are readable.
        let paths = unsafe { xdg(&paths) }?;
        let values = match operation {
            0 => paths
                .application_roots()
                .into_iter()
                .map(|v| (v, false))
                .collect(),
            1 => paths
                .desktop_names()
                .into_iter()
                .map(|v| (v, false))
                .collect(),
            2 => paths.mime_search_locations(),
            _ => return Err(INVALID),
        };
        // SAFETY: writable caller output.
        unsafe { output(out, string_snapshot(values)) }
    })
}
/// # Safety
/// Strings snapshot live until readers finish.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_desktop_strings_view(
    input: *const ExplorerDesktopStrings,
) -> ExplorerDesktopStringList {
    if input.is_null() {
        return ExplorerDesktopStringList {
            values: list(&[]),
            desktop_specific: ptr::null(),
        };
    }
    // SAFETY: caller keeps immutable snapshot alive.
    let input = unsafe { &*input };
    ExplorerDesktopStringList {
        values: list(&input.views),
        desktop_specific: input.flags.as_ptr(),
    }
}
/// # Safety
/// Snapshot null or allocation freed exactly once, after readers finish.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_desktop_strings_free(input: *mut ExplorerDesktopStrings) {
    if !input.is_null() {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            // SAFETY: ownership returns exactly once.
            drop(unsafe { Box::from_raw(input) });
        }));
    }
}
/// # Safety
/// `value` is a readable UTF-16 range; `out` is writable and separate.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_mime_path_selection_new(
    value: ExplorerCoreUtf16String,
    out: *mut *mut ExplorerMimePathSelection,
) -> i32 {
    status(|| {
        if out.is_null()
            || value.len > isize::MAX as usize / std::mem::size_of::<u16>()
            || (value.data.is_null() && value.len != 0)
        {
            return Err(INVALID);
        }
        // SAFETY: caller provides a readable UTF-16 range. Empty ranges need no pointer.
        let units = if value.len == 0 {
            &[]
        } else {
            unsafe { slice::from_raw_parts(value.data, value.len) }
        };
        unsafe {
            *out = Box::into_raw(Box::new(ExplorerMimePathSelection(
                mime_apps::MimePathSelection::from_qt_utf16(units),
            )))
        };
        Ok(())
    })
}
/// # Safety
/// `selection` is null or a live handle returned by `explorer_mime_path_selection_new`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_mime_path_selection_is_explicit(
    selection: *const ExplorerMimePathSelection,
) -> bool {
    if selection.is_null() {
        return false;
    }
    // SAFETY: caller provides a live immutable handle.
    unsafe { (*selection).0.is_explicit() }
}
/// # Safety
/// `selection` is null or a live handle returned by `explorer_mime_path_selection_new`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_mime_path_selection_free(
    selection: *mut ExplorerMimePathSelection,
) {
    if !selection.is_null() {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            // SAFETY: ownership is returned exactly once.
            drop(unsafe { Box::from_raw(selection) });
        }));
    }
}

/// # Safety
/// Inputs/read-only catalog live; output writable and separate.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_mime_query(
    mime: ExplorerCoreString,
    paths: ExplorerCoreStringList,
    input: *const ExplorerDesktopCatalog,
    defaults: bool,
    out: *mut *mut ExplorerDesktopStrings,
) -> i32 {
    status(|| {
        if input.is_null() {
            return Err(INVALID);
        }
        // SAFETY: caller provides readable inputs and immutable live catalog.
        let (mime, paths) = unsafe { (text(&mime)?, strings(&paths)?) };
        // SAFETY: input handle is alive, output writable.
        unsafe {
            output(
                out,
                string_snapshot(
                    mime_apps::query(&mime, &paths, &(*input).applications, defaults)
                        .into_iter()
                        .map(|v| (v, false))
                        .collect(),
                ),
            )
        }
    })
}
/// # Safety
/// Input strings/read-only catalog live; output writable and separate.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_mime_valid_default(
    mime: ExplorerCoreString,
    id: ExplorerCoreString,
    input: *const ExplorerDesktopCatalog,
    out: *mut bool,
) -> i32 {
    status(|| {
        if input.is_null() || out.is_null() {
            return Err(INVALID);
        }
        // SAFETY: caller supplies readable strings, live catalog and writable output.
        unsafe {
            *out = mime_apps::valid_default(&text(&mime)?, &text(&id)?, &(*input).applications)
        };
        Ok(())
    })
}
/// # Safety
/// Input strings/read-only catalog live; output writable and separate.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_mime_update(
    contents: ExplorerCoreString,
    mime: ExplorerCoreString,
    id: ExplorerCoreString,
    input: *const ExplorerDesktopCatalog,
    out: *mut ExplorerCoreBytes,
) -> i32 {
    status(|| {
        if input.is_null() {
            return Err(INVALID);
        }
        // SAFETY: caller supplies readable strings and immutable catalog.
        let prepared = unsafe {
            mime_apps::prepare_update(
                &text(&contents)?,
                &text(&mime)?,
                &text(&id)?,
                &(*input).applications,
            )
        }
        .ok_or(INVALID)?;
        // SAFETY: writable caller output receives the allocation.
        unsafe { bytes(out, prepared) }
    })
}

/// # Safety
/// `path` is a readable UTF-8 range.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_mime_prepare_directory(path: ExplorerCoreString) -> i32 {
    status(|| {
        // SAFETY: caller supplies a readable string.
        let path = unsafe { text(&path) }?;
        let path = std::path::Path::new(&path);
        if path.file_name().is_none() {
            return Err(INVALID);
        }
        std::fs::create_dir_all(crate::recent::save_parent(path)).map_err(|_| INVALID)
    })
}

/// # Safety
/// Strings and the catalog are live; caller holds the existing MIME file lock.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_mime_update_file(
    path: ExplorerCoreString,
    mime: ExplorerCoreString,
    id: ExplorerCoreString,
    input: *const ExplorerDesktopCatalog,
) -> i32 {
    status(|| {
        if input.is_null() {
            return Err(INVALID);
        }
        // SAFETY: caller supplies live strings and an immutable catalog.
        unsafe {
            mime_apps::update_file(
                std::path::Path::new(&text(&path)?),
                &text(&mime)?,
                &text(&id)?,
                &(*input).applications,
            )
            .map_err(|_| INVALID)
        }
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    unsafe fn read(value: &ExplorerCoreString) -> String {
        // SAFETY: test callers pass live view ranges.
        unsafe { text(value) }.unwrap()
    }

    #[test]
    fn mime_path_selection_rejects_invalid_utf16_ranges_without_touching_output() {
        let unit = 0u16;
        let sentinel = 1usize as *mut ExplorerMimePathSelection;
        // SAFETY: Both invalid descriptors must be rejected before dereferencing; output is valid.
        unsafe {
            for value in [
                ExplorerCoreUtf16String {
                    data: ptr::null(),
                    len: 1,
                },
                ExplorerCoreUtf16String {
                    data: &unit,
                    len: isize::MAX as usize / std::mem::size_of::<u16>() + 1,
                },
            ] {
                let mut output = sentinel;
                assert_eq!(
                    explorer_mime_path_selection_new(value, &mut output),
                    INVALID
                );
                assert_eq!(output, sentinel);
            }
        }
    }

    #[test]
    fn discovery_gates_requests_and_rejects_stale_generations() {
        // SAFETY: the state is exclusively accessed and freed exactly once.
        unsafe {
            let state = explorer_desktop_discovery_new();
            assert!(!state.is_null());
            let mut accepted = false;
            let mut first_generation = 0;
            assert_eq!(
                explorer_desktop_discovery_request(
                    state,
                    false,
                    &mut accepted,
                    &mut first_generation,
                ),
                OK
            );
            assert!(accepted);
            assert_eq!(first_generation, 1);

            let mut ignored_generation = 0;
            assert_eq!(
                explorer_desktop_discovery_request(
                    state,
                    true,
                    &mut accepted,
                    &mut ignored_generation,
                ),
                OK
            );
            assert!(!accepted);
            assert_eq!(ignored_generation, first_generation);

            let mut second_generation = 0;
            assert_eq!(
                explorer_desktop_discovery_request(
                    state,
                    false,
                    &mut accepted,
                    &mut second_generation,
                ),
                OK
            );
            assert!(accepted);
            assert_eq!(second_generation, first_generation + 1);

            assert_eq!(
                explorer_desktop_discovery_accept(state, first_generation, &mut accepted),
                OK
            );
            assert!(!accepted);
            assert!(!explorer_desktop_discovery_ready(state));
            assert_eq!(
                explorer_desktop_discovery_accept(state, second_generation, &mut accepted),
                OK
            );
            assert!(accepted);
            assert!(explorer_desktop_discovery_ready(state));
            assert_eq!(
                explorer_desktop_discovery_request(
                    state,
                    false,
                    &mut accepted,
                    &mut ignored_generation,
                ),
                OK
            );
            assert!(!accepted);
            explorer_desktop_discovery_free(state);
        }
    }

    #[test]
    fn imported_catalog_and_query_results_own_their_strings() {
        let mut name = String::from("Original name");
        let mime = [view("text/plain")];
        let input = ExplorerDesktopApplication {
            id: view("editor.desktop"),
            name: view(&name),
            icon: view("editor"),
            path: view("/editor.desktop"),
            exec: view("editor"),
            kind: view("Application"),
            mime_types: list(&mime),
            hidden: false,
            no_display: false,
        };
        // SAFETY: all input ranges live for import; outputs are separate. Every snapshot is freed once.
        unsafe {
            let mut catalog = ptr::null_mut();
            assert_eq!(
                explorer_desktop_catalog_import(&input, 1, list(&[]), &mut catalog),
                OK
            );
            name.clear();
            assert_eq!(
                read(&(*explorer_desktop_catalog_view(catalog).items).name),
                "Original name"
            );
            let mut result = ptr::null_mut();
            assert_eq!(
                explorer_mime_query(view("text/plain"), list(&[]), catalog, false, &mut result),
                OK
            );
            explorer_desktop_catalog_free(catalog);
            let result_view = explorer_desktop_strings_view(result);
            assert_eq!(result_view.values.len, 1);
            assert_eq!(read(&*result_view.values.items), "editor.desktop");
            explorer_desktop_strings_free(result);
        }
    }

    #[test]
    fn xdg_expansion_results_are_independent_of_source_snapshot() {
        // SAFETY: readable static strings and separate writable outputs; each allocation freed once.
        unsafe {
            let mut snapshot = ptr::null_mut();
            assert_eq!(
                explorer_xdg_environment(list(&[]), list(&[]), view("/home/test"), &mut snapshot),
                OK
            );
            let paths = explorer_xdg_view(snapshot);
            assert_eq!(read(&paths.config_home), "/home/test/.config");
            let mut result = ptr::null_mut();
            assert_eq!(explorer_xdg_expand(paths, 0, &mut result), OK);
            explorer_xdg_free(snapshot);
            let result_view = explorer_desktop_strings_view(result);
            assert_eq!(
                read(&*result_view.values.items),
                "/home/test/.local/share/applications"
            );
            explorer_desktop_strings_free(result);
        }
    }

    #[test]
    fn update_bytes_are_owned_and_invalid_selection_does_not_allocate() {
        let input = catalog(vec![DesktopApplication {
            id: "editor.desktop".into(),
            kind: "Application".into(),
            exec: "editor".into(),
            ..Default::default()
        }]);
        // SAFETY: immutable catalog and static string ranges remain live throughout calls.
        unsafe {
            let mut output = ExplorerCoreBytes {
                data: ptr::null_mut(),
                len: 0,
            };
            assert_eq!(
                explorer_mime_update(
                    view("# keep\n"),
                    view("text/plain"),
                    view("missing"),
                    &*input,
                    &mut output
                ),
                INVALID
            );
            assert!(output.data.is_null());
            assert_eq!(
                explorer_mime_update(
                    view("# keep\n"),
                    view("text/plain"),
                    view("editor"),
                    &*input,
                    &mut output
                ),
                OK
            );
            drop(input);
            let content = str::from_utf8(slice::from_raw_parts(output.data, output.len)).unwrap();
            assert!(content.starts_with("# keep\n"));
            assert!(content.contains("text/plain=editor.desktop;"));
            crate::explorer_core_bytes_free(output);
        }
    }

    #[test]
    fn malformed_utf8_null_outputs_and_mismatched_arrays_are_rejected() {
        let malformed = [0xff];
        // SAFETY: malformed bytes are readable; intentionally null outputs/ranges are rejected.
        unsafe {
            let mut output = ExplorerCoreBytes {
                data: ptr::null_mut(),
                len: 0,
            };
            assert_eq!(
                explorer_desktop_normalize_id(
                    ExplorerCoreString {
                        data: malformed.as_ptr(),
                        len: 1
                    },
                    &mut output
                ),
                INVALID
            );
            assert_eq!(
                explorer_desktop_normalize_id(view("editor"), ptr::null_mut()),
                INVALID
            );
            let mut snapshot = ptr::null_mut();
            let names = [view("HOME")];
            assert_eq!(
                explorer_xdg_environment(list(&names), list(&[]), view("/home"), &mut snapshot),
                INVALID
            );
            let mut imported = ptr::null_mut();
            assert_eq!(
                explorer_desktop_catalog_import(ptr::null(), 1, list(&[]), &mut imported),
                INVALID
            );
        }
    }
}
