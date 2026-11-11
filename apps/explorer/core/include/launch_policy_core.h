#ifndef ASTREA_EXPLORER_LAUNCH_POLICY_CORE_H
#define ASTREA_EXPLORER_LAUNCH_POLICY_CORE_H
#include "backend_protocol_core.h"
#include "directory_index_core.h"
#ifdef __cplusplus
extern "C" {
#endif
enum ExplorerLaunchKind {
    EXPLORER_LAUNCH_DIRECTORY,
    EXPLORER_LAUNCH_FILE,
    EXPLORER_LAUNCH_DESKTOP,
    EXPLORER_LAUNCH_WINDOWS,
    EXPLORER_LAUNCH_DESKTOP_TARGETS,
};
enum ExplorerWallpaperProvider {
    EXPLORER_WALLPAPER_NONE,
    EXPLORER_WALLPAPER_AWWW,
    EXPLORER_WALLPAPER_SWWW,
};
ExplorerBackendArguments *explorer_launch_arguments(uint8_t kind, ExplorerCoreString path,
                                                   ExplorerCoreStringList files, ExplorerCoreStringList urls);
uint8_t explorer_launch_item(ExplorerCoreString path, bool directory);
uint8_t explorer_wallpaper_provider(bool awww, bool swww);
ExplorerCoreString explorer_wallpaper_subcommand(void);
bool explorer_wallpaper_exit(bool normal, int32_t code);
typedef struct ExplorerWallpaperRequests ExplorerWallpaperRequests;
typedef struct ExplorerWallpaperTerminal {
    bool accepted;
    bool ok;
    /* 0 = no error, 1 = use supplied stderr/process error, 2 = fallback text. */
    uint8_t error_kind;
} ExplorerWallpaperTerminal;
ExplorerWallpaperRequests *explorer_wallpaper_requests_new(void);
void explorer_wallpaper_requests_free(ExplorerWallpaperRequests *state);
uint64_t explorer_wallpaper_request_begin(ExplorerWallpaperRequests *state);
ExplorerWallpaperTerminal explorer_wallpaper_request_terminal(ExplorerWallpaperRequests *state, uint64_t id,
                                                               bool normal_exit, int32_t exit_code,
                                                               bool has_error_text);
ExplorerCoreString explorer_wallpaper_unavailable_error(void);
ExplorerCoreString explorer_wallpaper_failure_error(void);
ExplorerCoreString explorer_launch_error(bool valid, bool missing);
bool explorer_launch_program_missing(ExplorerDirectoryKey program);
#ifdef __cplusplus
}
#endif
#endif
