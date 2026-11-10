#ifndef ASTREA_EXPLORER_SETTINGS_CORE_H
#define ASTREA_EXPLORER_SETTINGS_CORE_H
#include "directory_index_core.h"
#ifdef __cplusplus
extern "C" {
#endif

enum ExplorerSettingsField {
    EXPLORER_SETTINGS_SHOW_PREVIEW = 1 << 0,
    EXPLORER_SETTINGS_PREVIEWS_ENABLED = 1 << 1,
    EXPLORER_SETTINGS_SORT_ASCENDING = 1 << 2,
    EXPLORER_SETTINGS_SHOW_HIDDEN = 1 << 3,
    EXPLORER_SETTINGS_FOLDERS_FIRST = 1 << 4,
    EXPLORER_SETTINGS_GROUPING_ENABLED = 1 << 5,
    EXPLORER_SETTINGS_CURRENT_PATH = 1 << 6,
    EXPLORER_SETTINGS_VIEW_MODE = 1 << 7,
    EXPLORER_SETTINGS_SORT_FIELD = 1 << 8,
    EXPLORER_SETTINGS_AUTO_MOUNT = 1 << 9,
    EXPLORER_SETTINGS_FAVORITES = 1 << 10,
    EXPLORER_SETTINGS_HIDDEN_FAVORITES = 1 << 11,
    EXPLORER_SETTINGS_ZOOM = 1 << 12,
};
typedef struct ExplorerSettingsView {
    ExplorerDirectoryKey current_path;
    ExplorerDirectoryKey view_mode;
    ExplorerDirectoryKey sort_field;
    ExplorerDirectoryKey auto_mount;
    ExplorerDirectoryKey favorites;
    ExplorerDirectoryKey hidden_favorites;
    double zoom;
    uint32_t flags;
} ExplorerSettingsView;
typedef struct ExplorerSettingsChange {
    double zoom;
    uint32_t changed;
} ExplorerSettingsChange;

/* Defaults borrow static UTF-16. Compare borrows input ranges for the call;
 * its result contains the normalized zoom and the fields that changed. */
ExplorerSettingsView explorer_settings_defaults(void);
typedef struct StoredSettings StoredSettings;
/* Kind: 0 string, 1 bool, 2 double. String views borrow callback storage. */
typedef bool (*ExplorerSettingsRead)(void *, const char *, uint8_t,
                                     ExplorerDirectoryKey *, bool *, double *);
typedef void (*ExplorerSettingsWrite)(void *, const char *, uint8_t,
                                      ExplorerDirectoryKey, bool, double);
StoredSettings *explorer_settings_load(void *context, ExplorerSettingsRead read);
ExplorerSettingsView explorer_settings_loaded_view(const StoredSettings *state);
void explorer_settings_loaded_free(StoredSettings *state);
bool explorer_settings_save(const ExplorerSettingsView *state, void *context,
                            ExplorerSettingsWrite write);
StoredSettings *explorer_settings_load_ini(const char *utf8_path);
bool explorer_settings_ini_compatible(const char *utf8_path);
bool explorer_settings_save_ini(const char *utf8_path, const ExplorerSettingsView *state);
ExplorerSettingsChange explorer_settings_compare(const ExplorerSettingsView *before,
                                                 const ExplorerSettingsView *after);
enum ExplorerZoomStep { EXPLORER_ZOOM_RESET, EXPLORER_ZOOM_IN, EXPLORER_ZOOM_OUT };
double explorer_settings_zoom_step(double current, uint8_t operation);
#ifdef __cplusplus
}
#endif
#endif
