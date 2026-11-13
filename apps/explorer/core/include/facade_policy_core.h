#ifndef ASTREA_EXPLORER_FACADE_POLICY_CORE_H
#define ASTREA_EXPLORER_FACADE_POLICY_CORE_H
#include "directory_index_core.h"
#ifdef __cplusplus
extern "C" {
#endif

/* One Qt thread owns the state. View strings borrow exact UTF-16 until the
 * next mutation or free. Input strings borrow readable ranges for the call. */
typedef struct ExplorerFacadeMetrics ExplorerFacadeMetrics;
typedef struct ExplorerFacadeActions ExplorerFacadeActions;
typedef struct ExplorerFacadeModelRevision ExplorerFacadeModelRevision;
typedef struct ExplorerFacadeDialog ExplorerFacadeDialog;
typedef struct ExplorerFacadeUiState ExplorerFacadeUiState;
ExplorerFacadeUiState *explorer_facade_ui_state_new(void);
void explorer_facade_ui_state_free(ExplorerFacadeUiState *state);
bool explorer_facade_ui_state_show_preview(const ExplorerFacadeUiState *state);
bool explorer_facade_ui_state_set_show_preview(ExplorerFacadeUiState *state, bool value);
ExplorerDirectoryKey explorer_facade_ui_state_open_with_path(const ExplorerFacadeUiState *state);
bool explorer_facade_ui_state_set_open_with_path(ExplorerFacadeUiState *state, ExplorerDirectoryKey path);
ExplorerFacadeDialog *explorer_facade_dialog_new(void);
void explorer_facade_dialog_free(ExplorerFacadeDialog *state);
bool explorer_facade_dialog_active(const ExplorerFacadeDialog *state);
ExplorerDirectoryKey explorer_facade_dialog_mode(const ExplorerFacadeDialog *state);
size_t explorer_facade_dialog_pattern_count(const ExplorerFacadeDialog *state);
ExplorerDirectoryKey explorer_facade_dialog_pattern(const ExplorerFacadeDialog *state, size_t index);
bool explorer_facade_dialog_set_active(ExplorerFacadeDialog *state, bool active);
bool explorer_facade_dialog_set_mode(ExplorerFacadeDialog *state, ExplorerDirectoryKey mode);
bool explorer_facade_dialog_set_patterns(ExplorerFacadeDialog *state, const ExplorerDirectoryKey *patterns, size_t count);
bool explorer_facade_dialog_state_matches(const ExplorerFacadeDialog *state, bool is_directory, ExplorerDirectoryKey name);
ExplorerFacadeModelRevision *explorer_facade_model_revision_new(void);
void explorer_facade_model_revision_free(ExplorerFacadeModelRevision *state);
int32_t explorer_facade_model_revision_advance(ExplorerFacadeModelRevision *state);
int32_t explorer_facade_model_revision_value(const ExplorerFacadeModelRevision *state);
enum ExplorerFacadeAction { EXPLORER_FACADE_APPIMAGE, EXPLORER_FACADE_WALLPAPER };
ExplorerFacadeActions *explorer_facade_actions_new(void);
void explorer_facade_actions_free(ExplorerFacadeActions *state);
bool explorer_facade_actions_start(ExplorerFacadeActions *state, uint8_t kind, bool available);
bool explorer_facade_actions_complete_install(ExplorerFacadeActions *state, ExplorerCoreString operation);
void explorer_facade_actions_complete_wallpaper(ExplorerFacadeActions *state);
bool explorer_facade_actions_running(const ExplorerFacadeActions *state, uint8_t kind);
typedef ExplorerDirectoryKey (*ExplorerSelectedName)(void *context, int32_t row);
int32_t explorer_facade_selected_item_index(ExplorerDirectoryKey selected, int32_t rows,
                                           ExplorerSelectedName name, void *context);
typedef struct ExplorerFacadeCounts {
    int64_t bytes;
    int64_t file_count;
    int64_t directory_count;
    int64_t unreadable_count;
    int64_t scanned_entry_count;
} ExplorerFacadeCounts;
typedef struct ExplorerFacadeMetricsView {
    uint64_t id;
    bool running;
    ExplorerDirectoryKey state;
    ExplorerFacadeCounts counts;
    ExplorerDirectoryKey error;
} ExplorerFacadeMetricsView;
enum ExplorerFacadeTrashCompletion {
    EXPLORER_TRASH_IGNORE,
    EXPLORER_TRASH_REFRESH,
    EXPLORER_TRASH_REFRESH_SELECTION,
};
enum ExplorerFacadeTrashAction {
    EXPLORER_TRASH_NO_ACTION,
    EXPLORER_TRASH_MOVE,
    EXPLORER_TRASH_DELETE,
    EXPLORER_TRASH_RESTORE,
};
ExplorerFacadeMetrics *explorer_facade_metrics_new(void);
void explorer_facade_metrics_free(ExplorerFacadeMetrics *state);
ExplorerFacadeMetricsView explorer_facade_metrics_view(const ExplorerFacadeMetrics *state);
uint64_t explorer_facade_metrics_prepare(ExplorerFacadeMetrics *state, bool has_paths);
bool explorer_facade_metrics_can_start(const ExplorerFacadeMetrics *state, uint64_t epoch);
bool explorer_facade_metrics_started(ExplorerFacadeMetrics *state, uint64_t epoch, uint64_t id, bool service);
bool explorer_facade_metrics_accepts(const ExplorerFacadeMetrics *state, uint64_t id);
bool explorer_facade_metrics_update(ExplorerFacadeMetrics *state, uint64_t id, bool finished,
                                    ExplorerDirectoryKey label, ExplorerFacadeCounts counts,
                                    ExplorerDirectoryKey error);
bool explorer_facade_metrics_failed(ExplorerFacadeMetrics *state, uint64_t id, ExplorerDirectoryKey error);
bool explorer_facade_trash_uses_xdg(ExplorerDirectoryKey path);
/* Qt is consulted only for resource paths or strings the platform encoding
 * cannot represent faithfully. */
bool explorer_facade_path_exists(ExplorerDirectoryKey path,
                                 bool (*qt_exists)(void *, ExplorerDirectoryKey), void *context);
size_t explorer_facade_join_path(ExplorerDirectoryKey base, ExplorerDirectoryKey name,
                                 uint16_t *output, size_t capacity);
size_t explorer_facade_path(uint8_t kind, ExplorerDirectoryKey runtime, ExplorerDirectoryKey uid,
                            ExplorerDirectoryKey xdg_data, ExplorerDirectoryKey home,
                            uint16_t *output, size_t capacity);
bool explorer_facade_is_trash(ExplorerDirectoryKey path, ExplorerDirectoryKey files);
bool explorer_facade_is_virtual_trash(ExplorerDirectoryKey path);
uint8_t explorer_facade_trash_completion(const uint8_t *data, size_t len);
bool explorer_facade_trash_item_completed(const uint8_t *data, size_t len);
typedef struct ExplorerFacadeTrashItem {
    ExplorerDirectoryKey status;
    ExplorerDirectoryKey path;
} ExplorerFacadeTrashItem;
/* Writes indices of completed nonempty paths; returns SIZE_MAX on invalid input. */
size_t explorer_facade_trash_selection(const ExplorerFacadeTrashItem *items, size_t count,
                                       bool ok, size_t *indices, bool *clear_selection);
uint8_t explorer_facade_trash_action(bool in_trash, bool restore, bool has_selection);
bool explorer_facade_trash_has_metadata(const ExplorerDirectoryKey *paths, size_t count);
bool explorer_facade_record_recent(bool has_path, bool recent, bool trash, bool dialog);
bool explorer_facade_restore_metadata(bool has_row, bool has_metadata);
enum ExplorerFacadeDropPath { EXPLORER_DROP_NONE, EXPLORER_DROP_LOCAL, EXPLORER_DROP_TEXT };
uint8_t explorer_facade_drop_path(bool local_url, bool no_scheme, bool has_text);
bool explorer_facade_dialog_matches(bool is_directory, ExplorerDirectoryKey name,
                                    const ExplorerDirectoryKey *patterns, size_t count);
#ifdef __cplusplus
}
#endif
#endif
