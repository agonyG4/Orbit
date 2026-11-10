#ifndef ASTREA_EXPLORER_RUNTIME_PATHS_CORE_H
#define ASTREA_EXPLORER_RUNTIME_PATHS_CORE_H
#include "directory_index_core.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef struct ExplorerRuntimeResolution ExplorerRuntimeResolution;
typedef struct ExplorerRuntimeInput {
    bool explicit_set;
    ExplorerDirectoryKey supplied;
    ExplorerDirectoryKey executable;
    ExplorerDirectoryKey development;
    ExplorerDirectoryKey home;
} ExplorerRuntimeInput;
typedef struct ExplorerRuntimeView {
    ExplorerDirectoryKey root;
    ExplorerDirectoryKey explorer_directory;
    ExplorerDirectoryKey main_qml;
    ExplorerDirectoryKey backend;
    ExplorerDirectoryKey launcher;
    size_t import_count;
    size_t diagnostic_count;
    bool valid;
    bool backend_available;
    bool launch_available;
    bool normal_ready;
    bool portal_ready;
} ExplorerRuntimeView;
enum ExplorerRuntimeProbeKind {
    EXPLORER_RUNTIME_FILE = 1,
    EXPLORER_RUNTIME_DIRECTORY,
    EXPLORER_RUNTIME_EXECUTABLE,
};
typedef bool (*ExplorerRuntimeProbe)(void *context, ExplorerDirectoryKey path, uint8_t kind);
typedef ExplorerDirectoryKey (*ExplorerRuntimeNormalize)(void *context, ExplorerDirectoryKey base,
                                                         ExplorerDirectoryKey relative, bool join);

/* Callbacks borrow their inputs synchronously. The normalized view must remain
 * valid until the next callback. Result views borrow from the resolution. */
ExplorerRuntimeResolution *explorer_runtime_resolve(const ExplorerRuntimeInput *input,
                                                     ExplorerRuntimeProbe probe,
                                                     ExplorerRuntimeNormalize normalize, void *context);
ExplorerRuntimeView explorer_runtime_view(const ExplorerRuntimeResolution *paths);
ExplorerDirectoryKey explorer_runtime_list_item(const ExplorerRuntimeResolution *paths,
                                                bool diagnostic, size_t index);
void explorer_runtime_free(ExplorerRuntimeResolution *paths);
typedef struct ExplorerRuntimeStartupPlan {
    uint8_t mode;
    bool standalone_test;
    bool require_runtime;
    bool prime_navigation;
} ExplorerRuntimeStartupPlan;
enum ExplorerRuntimeStartupMode {
    EXPLORER_RUNTIME_NORMAL,
    EXPLORER_RUNTIME_BOOTSTRAP,
    EXPLORER_RUNTIME_PORTAL,
};
ExplorerRuntimeStartupPlan explorer_runtime_startup_plan(bool bootstrap, bool portal, bool self_test);
enum ExplorerRuntimeStartFolder {
    EXPLORER_RUNTIME_OVERRIDE_FOLDER,
    EXPLORER_RUNTIME_SAVED_FOLDER,
    EXPLORER_RUNTIME_HOME_FOLDER,
};
uint8_t explorer_runtime_start_folder(bool has_override, bool has_saved);
#ifdef __cplusplus
}
#endif
#endif
