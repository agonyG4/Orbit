#ifndef ASTREA_EXPLORER_WINDOWS_LAUNCH_CORE_H
#define ASTREA_EXPLORER_WINDOWS_LAUNCH_CORE_H
#include "directory_index_core.h"
#ifdef __cplusplus
extern "C" {
#endif

/* UI-thread state. View strings borrow until the next mutation or free.
 * Process chunks are raw bytes; all returned strings are valid UTF-8. */
typedef struct ExplorerWindowsLaunch ExplorerWindowsLaunch;
typedef struct ExplorerWindowsLaunchView {
    bool running;
    ExplorerCoreString status;
    ExplorerCoreString error;
    ExplorerCoreString runner;
    ExplorerCoreString machine;
    size_t warning_count;
} ExplorerWindowsLaunchView;

ExplorerWindowsLaunch *explorer_windows_launch_new(void);
void explorer_windows_launch_free(ExplorerWindowsLaunch *state);
ExplorerWindowsLaunchView explorer_windows_launch_view(const ExplorerWindowsLaunch *state);
ExplorerCoreString explorer_windows_launch_warning(const ExplorerWindowsLaunch *state, size_t index);
bool explorer_windows_launch_begin(ExplorerWindowsLaunch *state, bool process_busy, bool has_program,
                                   bool missing_program, size_t argument_count,
                                   ExplorerDirectoryKey mode, ExplorerDirectoryKey target);
void explorer_windows_launch_append(ExplorerWindowsLaunch *state, bool stderr, ExplorerCoreString chunk);
bool explorer_windows_launch_finish(ExplorerWindowsLaunch *state, bool normal_exit, int32_t exit_code);
bool explorer_windows_launch_failed_to_start(ExplorerWindowsLaunch *state, ExplorerCoreString message);

#ifdef __cplusplus
}
#endif
#endif
