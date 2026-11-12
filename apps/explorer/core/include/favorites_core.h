#ifndef ASTREA_EXPLORER_FAVORITES_CORE_H
#define ASTREA_EXPLORER_FAVORITES_CORE_H
#include "explorer_core.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Synchronous UI-thread calls. Inputs are borrowed readable UTF-8 for the call;
 * arrays must be aligned/readable for their count. Outputs must be separate and
 * writable. Views belong to immutable handles, independently of later settings
 * changes, and expire only at free. PANIC is fatal. Invalid ABI inputs transfer
 * no allocation. No controller callbacks may run from number_text. */
typedef struct ExplorerFavorites ExplorerFavorites;
typedef struct ExplorerFavoritesEdit ExplorerFavoritesEdit;
typedef struct ExplorerFavoritesControllerState ExplorerFavoritesControllerState;
typedef struct ExplorerFavoritesInput
{
    ExplorerCoreString favorites_json, hidden_json, home, data_home, user_dirs;
    /* Qt-compatible QVariant number conversion. Input is a one-element JSON
     * array; output is borrowed UTF-8 until the next callback (copied at once).
     * The callback/context need only live through favorites_new. */
    void *context;
    int32_t (*number_text)(void *context, ExplorerCoreString json, ExplorerCoreString *out);
} ExplorerFavoritesInput;
typedef struct ExplorerFavoritesView
{
    ExplorerCoreString favorites_json, hidden_json;
    ExplorerCoreStringList default_paths;
} ExplorerFavoritesView;
typedef struct ExplorerFavoritesEditView
{
    /* 0 no edit, 1 favorite JSON, 2 hidden-default JSON. JSON is a compact array.
     * Qt retains native JSON byte formatting when persisting this value. */
    int32_t destination;
    ExplorerCoreString json;
} ExplorerFavoritesEditView;
int32_t explorer_favorites_new(const ExplorerFavoritesInput *input, ExplorerFavorites **out);
/* Reads user-dirs.dirs from the supplied home directory; ignores user_dirs. */
int32_t explorer_favorites_new_from_home(const ExplorerFavoritesInput *input, ExplorerFavorites **out);
void explorer_favorites_free(ExplorerFavorites *state);
ExplorerFavoritesView explorer_favorites_view(const ExplorerFavorites *state);
/* Stateless pin predicate: no settings parsing or user-directory file reads. */
int32_t explorer_favorites_can_pin(ExplorerCoreString path, ExplorerCoreString home,
                                   ExplorerCoreString data_home, bool *out);
/* query: 0 can pin, 1 is favorite. */
int32_t explorer_favorites_query(const ExplorerFavorites *state, int32_t query,
                                 ExplorerCoreString path, bool *out);
/* Writes one 0/1 byte per input path, retaining original indices and Qt values. */
int32_t explorer_favorites_visible(const ExplorerFavorites *state, ExplorerCoreStringList paths,
                                   uint8_t *out);
/* True when a drag's original visible items still match current settings. */
int32_t explorer_favorites_drag_snapshot_matches(const ExplorerFavorites *snapshot,
                                                  const ExplorerFavorites *current, bool *out);
/* operation: 0 pin, 1 remove, 2 commit drag (only when normalized order differs).
 * Commit items_json must be a JSON array. Other operations ignore its contents.
 * Every success returns an independently owned edit, including no-op edits. */
int32_t explorer_favorites_edit(const ExplorerFavorites *state, int32_t operation,
                                ExplorerCoreString path, ExplorerCoreString label,
                                ExplorerCoreString icon, ExplorerCoreString items_json,
                                ExplorerFavoritesEdit **out);
ExplorerFavoritesEditView explorer_favorites_edit_view(const ExplorerFavoritesEdit *edit);
void explorer_favorites_edit_free(ExplorerFavoritesEdit *edit);
/* Mutable state owned by one Qt controller. Access only from its Qt UI thread; not thread-safe. */
int32_t explorer_favorites_controller_state_new(ExplorerFavoritesControllerState **out);
void explorer_favorites_controller_state_free(ExplorerFavoritesControllerState *state);
int32_t explorer_favorites_controller_state_revision(const ExplorerFavoritesControllerState *state,
                                                     int32_t *out);
int32_t explorer_favorites_controller_state_advance_revision(
    const ExplorerFavoritesControllerState *state, int32_t *out);
/* Returns true only when this call acquires the non-reentrant commit flag. */
int32_t explorer_favorites_controller_state_begin_drag_commit(
    const ExplorerFavoritesControllerState *state, bool *out);
int32_t explorer_favorites_controller_state_drag_commit_in_progress(
    const ExplorerFavoritesControllerState *state, bool *out);
int32_t explorer_favorites_controller_state_end_drag_commit(
    const ExplorerFavoritesControllerState *state);
#ifdef __cplusplus
}
#endif
#endif
