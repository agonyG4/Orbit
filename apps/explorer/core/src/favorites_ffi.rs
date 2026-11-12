//! Immutable policy snapshots and persistence edits for the Qt favorites adapter.
#![deny(unsafe_op_in_unsafe_fn)]
use crate::favorites::Favorites;
use crate::{ExplorerCoreString, ExplorerCoreStringList};
use serde_json::Value;
use std::cell::Cell;
use std::ffi::c_void;
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::{ptr, slice, str};

#[repr(C)]
pub struct ExplorerFavoritesInput {
    favorites_json: ExplorerCoreString,
    hidden_json: ExplorerCoreString,
    home: ExplorerCoreString,
    data_home: ExplorerCoreString,
    user_dirs: ExplorerCoreString,
    context: *mut c_void,
    number_text: Option<
        unsafe extern "C" fn(*mut c_void, ExplorerCoreString, *mut ExplorerCoreString) -> i32,
    >,
}
pub struct ExplorerFavorites {
    policy: Favorites,
    favorites_json: String,
    hidden_json: String,
    paths: Vec<String>,
    path_views: Vec<ExplorerCoreString>,
}
#[repr(C)]
pub struct ExplorerFavoritesView {
    favorites_json: ExplorerCoreString,
    hidden_json: ExplorerCoreString,
    default_paths: ExplorerCoreStringList,
}
pub struct ExplorerFavoritesEdit {
    destination: i32,
    json: String,
}
#[derive(Default)]
pub struct ExplorerFavoritesControllerState {
    revision: Cell<i32>,
    drag_commit_in_progress: Cell<bool>,
}
impl ExplorerFavoritesControllerState {
    fn revision(&self) -> i32 {
        self.revision.get()
    }
    fn advance_revision(&self) -> i32 {
        let revision = self.revision.get().wrapping_add(1);
        self.revision.set(revision);
        revision
    }
    fn drag_commit_in_progress(&self) -> bool {
        self.drag_commit_in_progress.get()
    }
    fn begin_drag_commit(&self) -> bool {
        if self.drag_commit_in_progress.get() {
            false
        } else {
            self.drag_commit_in_progress.set(true);
            true
        }
    }
    fn end_drag_commit(&self) {
        self.drag_commit_in_progress.set(false);
    }
}
#[repr(C)]
pub struct ExplorerFavoritesEditView {
    destination: i32,
    json: ExplorerCoreString,
}

/// Controller-lifetime UI state owned by the Qt adapter.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_favorites_controller_state_new(
    out: *mut *mut ExplorerFavoritesControllerState,
) -> i32 {
    status(|| {
        if out.is_null() {
            return Err(1);
        }
        // SAFETY: caller provides a separate writable output pointer.
        unsafe { *out = Box::into_raw(Box::default()) };
        Ok(())
    })
}

/// # Safety
/// Null or a live controller state, freed once after all accesses finish.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_favorites_controller_state_free(
    state: *mut ExplorerFavoritesControllerState,
) {
    if !state.is_null() {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            // SAFETY: controller owns this handle and frees it exactly once.
            drop(unsafe { Box::from_raw(state) });
        }));
    }
}

/// # Safety
/// Live controller state and separate writable output.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_favorites_controller_state_revision(
    state: *const ExplorerFavoritesControllerState,
    out: *mut i32,
) -> i32 {
    status(|| {
        if state.is_null() || out.is_null() {
            return Err(1);
        }
        // SAFETY: state is live and output is separately writable.
        unsafe { *out = (*state).revision() };
        Ok(())
    })
}

/// # Safety
/// Live controller state and separate writable output.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_favorites_controller_state_advance_revision(
    state: *const ExplorerFavoritesControllerState,
    out: *mut i32,
) -> i32 {
    status(|| {
        if state.is_null() || out.is_null() {
            return Err(1);
        }
        // SAFETY: state is live and output is separately writable.
        unsafe { *out = (*state).advance_revision() };
        Ok(())
    })
}

/// # Safety
/// Live controller state and separate writable output.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_favorites_controller_state_begin_drag_commit(
    state: *const ExplorerFavoritesControllerState,
    out: *mut bool,
) -> i32 {
    status(|| {
        if state.is_null() || out.is_null() {
            return Err(1);
        }
        // SAFETY: state is live and output is separately writable.
        unsafe { *out = (*state).begin_drag_commit() };
        Ok(())
    })
}

/// # Safety
/// Live controller state and separate writable output.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_favorites_controller_state_drag_commit_in_progress(
    state: *const ExplorerFavoritesControllerState,
    out: *mut bool,
) -> i32 {
    status(|| {
        if state.is_null() || out.is_null() {
            return Err(1);
        }
        // SAFETY: state is live and output is separately writable.
        unsafe { *out = (*state).drag_commit_in_progress() };
        Ok(())
    })
}

/// # Safety
/// Live controller state.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_favorites_controller_state_end_drag_commit(
    state: *const ExplorerFavoritesControllerState,
) -> i32 {
    status(|| {
        if state.is_null() {
            return Err(1);
        }
        // SAFETY: state is live; access is synchronous on the Qt UI thread.
        unsafe { (*state).end_drag_commit() };
        Ok(())
    })
}
fn view(s: &str) -> ExplorerCoreString {
    ExplorerCoreString {
        data: s.as_ptr(),
        len: s.len(),
    }
}
fn status(f: impl FnOnce() -> Result<(), i32>) -> i32 {
    match catch_unwind(AssertUnwindSafe(f)) {
        Ok(Ok(())) => 0,
        Ok(Err(e)) => e,
        Err(_) => 2,
    }
}
unsafe fn array<'a, T>(data: *const T, len: usize) -> Result<&'a [T], i32> {
    if len > isize::MAX as usize / size_of::<T>() || (data.is_null() && len != 0) {
        return Err(1);
    }
    if len == 0 {
        Ok(&[])
    } else {
        // SAFETY: caller supplies a live aligned readable array for its length.
        Ok(unsafe { slice::from_raw_parts(data, len) })
    }
}
unsafe fn text(s: &ExplorerCoreString) -> Result<String, i32> {
    // SAFETY: calling export requires a readable UTF-8 input range for the call.
    str::from_utf8(unsafe { array(s.data, s.len) }?)
        .map(str::to_owned)
        .map_err(|_| 1)
}
/// # Safety
/// Inputs/callback context readable/live for the call, output separate/writable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_favorites_new(
    input: *const ExplorerFavoritesInput,
    out: *mut *mut ExplorerFavorites,
) -> i32 {
    // SAFETY: forwarded unchanged to the shared constructor.
    unsafe { construct(input, out, false) }
}

/// # Safety
/// Same contract as `explorer_favorites_new`; user directories are read from home.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_favorites_new_from_home(
    input: *const ExplorerFavoritesInput,
    out: *mut *mut ExplorerFavorites,
) -> i32 {
    // SAFETY: forwarded unchanged to the shared constructor.
    unsafe { construct(input, out, true) }
}

unsafe fn construct(
    input: *const ExplorerFavoritesInput,
    out: *mut *mut ExplorerFavorites,
    read_from_home: bool,
) -> i32 {
    status(|| {
        if input.is_null() || out.is_null() {
            return Err(1);
        }
        // SAFETY: caller supplies live input and nested readable descriptors.
        let (input, saved, hidden, home, data, supplied_dirs) = unsafe {
            let i = &*input;
            (
                i,
                text(&i.favorites_json)?,
                text(&i.hidden_json)?,
                text(&i.home)?,
                text(&i.data_home)?,
                text(&i.user_dirs)?,
            )
        };
        let dirs = if read_from_home {
            crate::favorites::read_user_directories(&home)
        } else {
            supplied_dirs
        };
        let conversion_failed = Cell::new(false);
        let convert = |value: &Value| -> String {
            match value {
                Value::String(s) => s.clone(),
                Value::Bool(b) => b.to_string(),
                Value::Number(_) => {
                    let Some(callback) = input.number_text else {
                        conversion_failed.set(true);
                        return String::new();
                    };
                    let json = format!("[{value}]");
                    let mut output = view("");
                    // SAFETY: callback/context supplied by Qt are live for construction;
                    // output bytes are copied before the next callback can replace them.
                    let converted = unsafe {
                        if callback(input.context, view(&json), &mut output) == 0 {
                            text(&output)
                        } else {
                            Err(1)
                        }
                    };
                    match converted {
                        Ok(s) => s,
                        Err(_) => {
                            conversion_failed.set(true);
                            String::new()
                        }
                    }
                }
                _ => String::new(),
            }
        };
        let policy = Favorites::new(&saved, &hidden, &home, &data, &dirs, &convert);
        if conversion_failed.get() {
            return Err(1);
        }
        let favorites_json = Value::Array(policy.items.clone()).to_string();
        let hidden_json = serde_json::json!(policy.hidden).to_string();
        let paths = policy.default_paths();
        let path_views = paths.iter().map(|p| view(p)).collect();
        let state = Box::new(ExplorerFavorites {
            policy,
            favorites_json,
            hidden_json,
            paths,
            path_views,
        });
        // SAFETY: caller supplies separate writable output; ownership transfers on success only.
        unsafe { *out = Box::into_raw(state) };
        Ok(())
    })
}
/// # Safety
/// Null or a live returned handle; free exactly once after views/calls finish.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_favorites_free(state: *mut ExplorerFavorites) {
    if !state.is_null() {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            // SAFETY: caller transfers ownership back exactly once.
            drop(unsafe { Box::from_raw(state) });
        }));
    }
}
/// # Safety
/// State is live until all returned borrowed views expire.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_favorites_view(
    state: *const ExplorerFavorites,
) -> ExplorerFavoritesView {
    if state.is_null() {
        return ExplorerFavoritesView {
            favorites_json: view("[]"),
            hidden_json: view("[]"),
            default_paths: ExplorerCoreStringList {
                items: ptr::null(),
                len: 0,
            },
        };
    }
    // SAFETY: caller retains the immutable handle for the entire view use.
    let s = unsafe { &*state };
    ExplorerFavoritesView {
        favorites_json: view(&s.favorites_json),
        hidden_json: view(&s.hidden_json),
        default_paths: ExplorerCoreStringList {
            items: s.path_views.as_ptr(),
            len: s.paths.len(),
        },
    }
}
/// # Safety
/// Inputs readable UTF-8 for the call and out separate/writable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_favorites_can_pin(
    path: ExplorerCoreString,
    home: ExplorerCoreString,
    data_home: ExplorerCoreString,
    out: *mut bool,
) -> i32 {
    status(|| {
        if out.is_null() {
            return Err(1);
        }
        // SAFETY: caller supplies readable strings and separate writable output.
        unsafe {
            let (path, home, data) = (text(&path)?, text(&home)?, text(&data_home)?);
            *out = crate::favorites::can_pin(&path, &home, &data);
        }
        Ok(())
    })
}
/// # Safety
/// Live state, readable path and separate writable boolean output.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_favorites_query(
    state: *const ExplorerFavorites,
    query: i32,
    path: ExplorerCoreString,
    out: *mut bool,
) -> i32 {
    status(|| {
        if state.is_null() || out.is_null() || !(0..=1).contains(&query) {
            return Err(1);
        }
        // SAFETY: caller supplies readable path/live state and writable output.
        unsafe {
            let path = text(&path)?;
            *out = if query == 0 {
                (*state).policy.can_pin(&path)
            } else {
                (*state).policy.contains(&path)
            };
        }
        Ok(())
    })
}
/// # Safety
/// Live state/readable string array; out writable for paths.len bytes, separate from inputs.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_favorites_visible(
    state: *const ExplorerFavorites,
    paths: ExplorerCoreStringList,
    out: *mut u8,
) -> i32 {
    status(|| {
        if state.is_null() || (out.is_null() && paths.len != 0) {
            return Err(1);
        }
        // SAFETY: caller supplies live state and readable array/descriptors.
        let paths: Vec<_> = unsafe { array(paths.items, paths.len)? }
            .iter()
            .map(|p| unsafe { text(p) })
            .collect::<Result<_, _>>()?;
        // Validate every input before touching the output.
        for (index, path) in paths.iter().enumerate() {
            // SAFETY: caller guarantees separate writable output for the entire count.
            unsafe { *out.add(index) = u8::from((*state).policy.visible(path)) };
        }
        Ok(())
    })
}
/// # Safety
/// Both states are live and immutable; `out` is a separate writable bool.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_favorites_drag_snapshot_matches(
    snapshot: *const ExplorerFavorites,
    current: *const ExplorerFavorites,
    out: *mut bool,
) -> i32 {
    status(|| {
        if snapshot.is_null() || current.is_null() || out.is_null() {
            return Err(1);
        }
        // SAFETY: caller supplies live immutable states and a separate output pointer.
        let matches = unsafe { (&*snapshot).policy.drag_snapshot_matches(&(&*current).policy) };
        unsafe { *out = matches };
        Ok(())
    })
}
/// # Safety
/// Live immutable state, readable inputs, separate writable output. See favorites_core.h.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_favorites_edit(
    state: *const ExplorerFavorites,
    operation: i32,
    path: ExplorerCoreString,
    label: ExplorerCoreString,
    icon: ExplorerCoreString,
    items_json: ExplorerCoreString,
    out: *mut *mut ExplorerFavoritesEdit,
) -> i32 {
    status(|| {
        if state.is_null() || out.is_null() || !(0..=2).contains(&operation) {
            return Err(1);
        }
        // SAFETY: caller supplies live state and readable inputs, copied before output writes.
        let (state, path, label, icon, items) = unsafe {
            (
                &*state,
                text(&path)?,
                text(&label)?,
                text(&icon)?,
                text(&items_json)?,
            )
        };
        let edit = match operation {
            0 => state.policy.pin(&path, &label, &icon),
            1 => state.policy.remove(&path),
            2 => {
                let Value::Array(items) = serde_json::from_str::<Value>(&items).map_err(|_| 1)?
                else {
                    return Err(1);
                };
                state.policy.commit(items)
            }
            _ => return Err(1),
        };
        let edit = Box::new(ExplorerFavoritesEdit {
            destination: edit.destination as i32,
            json: edit.value.to_string(),
        });
        // SAFETY: caller supplies separate writable output.
        unsafe { *out = Box::into_raw(edit) };
        Ok(())
    })
}
/// # Safety
/// Edit is live until all returned views expire.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_favorites_edit_view(
    edit: *const ExplorerFavoritesEdit,
) -> ExplorerFavoritesEditView {
    if edit.is_null() {
        return ExplorerFavoritesEditView {
            destination: 0,
            json: view("null"),
        };
    }
    // SAFETY: caller retains the immutable edit through every use of its views.
    let edit = unsafe { &*edit };
    ExplorerFavoritesEditView {
        destination: edit.destination,
        json: view(&edit.json),
    }
}
/// # Safety
/// Null or a live returned edit, freed once after views/calls finish.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_favorites_edit_free(edit: *mut ExplorerFavoritesEdit) {
    if !edit.is_null() {
        let _ = catch_unwind(AssertUnwindSafe(|| {
            // SAFETY: ownership transfers back exactly once.
            drop(unsafe { Box::from_raw(edit) });
        }));
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    fn parameters(saved: &str) -> ExplorerFavoritesInput {
        ExplorerFavoritesInput {
            favorites_json: view(saved),
            hidden_json: view("[]"),
            home: view("/home/test"),
            data_home: view("/data"),
            user_dirs: view(""),
            context: ptr::null_mut(),
            number_text: None,
        }
    }

    #[test]
    fn favorites_controller_state_tracks_wrapping_revision_and_commit_scope() {
        let state = ExplorerFavoritesControllerState::default();
        assert_eq!(state.revision(), 0);
        assert_eq!(state.advance_revision(), 1);
        assert_eq!(state.advance_revision(), 2);
        state.revision.set(i32::MAX);
        assert_eq!(state.advance_revision(), i32::MIN);

        assert!(state.begin_drag_commit());
        assert!(!state.begin_drag_commit());
        assert!(state.drag_commit_in_progress());
        state.end_drag_commit();
        assert!(!state.drag_commit_in_progress());
        assert!(state.begin_drag_commit());
    }
    unsafe fn create(saved: &str) -> *mut ExplorerFavorites {
        let mut state = ptr::null_mut();
        // SAFETY: input bytes and output remain live through the call.
        assert_eq!(
            unsafe { explorer_favorites_new(&parameters(saved), &mut state) },
            0
        );
        state
    }
    #[test]
    fn snapshots_and_edits_own_utf8_after_input_and_policy_destruction() {
        // SAFETY: live handles/inputs are freed exactly once after their borrowed view uses.
        unsafe {
            let saved = String::from(r#"["/写真/one"]"#);
            let state = create(&saved);
            drop(saved);
            let snapshot = explorer_favorites_view(state);
            assert!(
                text(&snapshot.favorites_json)
                    .unwrap()
                    .contains("/写真/one")
            );
            assert_eq!(snapshot.default_paths.len, 8);
            let mut edit = ptr::null_mut();
            assert_eq!(
                explorer_favorites_edit(
                    state,
                    0,
                    view("/写真/two"),
                    view("写真"),
                    view(""),
                    view(""),
                    &mut edit
                ),
                0
            );
            explorer_favorites_free(state);
            let result = explorer_favorites_edit_view(edit);
            assert_eq!(result.destination, 1);
            let json = text(&result.json).unwrap();
            assert!(json.contains("/写真/one"));
            assert!(json.contains("/写真/two"));
            explorer_favorites_edit_free(edit);
        }
    }
    #[test]
    fn invalid_inputs_never_write_outputs_or_allocate_edits() {
        // SAFETY: deliberate malformed descriptors/nulls are rejected; all live buffers and handles remain valid.
        unsafe {
            let state = create("[]");
            let invalid = [255];
            let mut edit = ptr::null_mut();
            assert_eq!(
                explorer_favorites_edit(
                    state,
                    99,
                    view(""),
                    view(""),
                    view(""),
                    view(""),
                    &mut edit
                ),
                1
            );
            assert_eq!(
                explorer_favorites_edit(
                    state,
                    2,
                    view(""),
                    view(""),
                    view(""),
                    view("{}"),
                    &mut edit
                ),
                1
            );
            assert!(edit.is_null());
            let mut answer = true;
            assert_eq!(
                explorer_favorites_query(
                    state,
                    0,
                    ExplorerCoreString {
                        data: invalid.as_ptr(),
                        len: 1
                    },
                    &mut answer
                ),
                1
            );
            assert!(answer);
            assert_eq!(
                explorer_favorites_query(state, 0, view(""), ptr::null_mut()),
                1
            );
            let paths = [
                view("/ok"),
                ExplorerCoreString {
                    data: ptr::null(),
                    len: 1,
                },
            ];
            let mut mask = [9, 9];
            assert_eq!(
                explorer_favorites_visible(
                    state,
                    ExplorerCoreStringList {
                        items: paths.as_ptr(),
                        len: 2
                    },
                    mask.as_mut_ptr()
                ),
                1
            );
            assert_eq!(mask, [9, 9]);
            assert_eq!(
                explorer_favorites_visible(
                    state,
                    ExplorerCoreStringList {
                        items: ptr::null(),
                        len: 1
                    },
                    mask.as_mut_ptr()
                ),
                1
            );
            assert_eq!(
                explorer_favorites_new(&parameters("[]"), ptr::null_mut()),
                1
            );
            let mut output = ptr::null_mut();
            assert_eq!(explorer_favorites_new(ptr::null(), &mut output), 1);
            // Numeric conversion must use the native Qt callback, never an approximation.
            assert_eq!(
                explorer_favorites_new(&parameters(r#"[{"path":1.5}]"#), &mut output),
                1
            );
            assert!(output.is_null());
            explorer_favorites_free(state);
        }
    }
    #[test]
    fn hidden_mask_and_stateless_trash_predicate_preserve_indices_and_defaults() {
        // SAFETY: readable input descriptors, separate writable outputs and live handle through use.
        unsafe {
            let mut p = parameters("[]");
            p.hidden_json = view(r#"["/home/test/Desktop","/hidden"]"#);
            let mut state = ptr::null_mut();
            assert_eq!(explorer_favorites_new(&p, &mut state), 0);
            let paths = [view("/visible"), view("/hidden/."), view("/visible")];
            let mut mask = [0; 3];
            assert_eq!(
                explorer_favorites_visible(
                    state,
                    ExplorerCoreStringList {
                        items: paths.as_ptr(),
                        len: 3
                    },
                    mask.as_mut_ptr()
                ),
                0
            );
            assert_eq!(mask, [1, 0, 1]);
            let mut answer = true;
            assert_eq!(
                explorer_favorites_can_pin(
                    view("/home/test/.local/share/Trash/files"),
                    view("/home/test"),
                    view("relative"),
                    &mut answer
                ),
                0
            );
            assert!(!answer);
            assert_eq!(
                explorer_favorites_can_pin(
                    view("/data/Trash/./files"),
                    view("/home/test"),
                    view("/data"),
                    &mut answer
                ),
                0
            );
            assert!(!answer);
            assert_eq!(
                explorer_favorites_can_pin(
                    view("/home/test/.local/share/Trash/files"),
                    view("/home/test"),
                    view("/data"),
                    &mut answer
                ),
                0
            );
            assert!(answer);
            explorer_favorites_free(state);
        }
    }
}
