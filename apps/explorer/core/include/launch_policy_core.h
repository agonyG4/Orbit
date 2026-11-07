#ifndef ASTREA_EXPLORER_LAUNCH_POLICY_CORE_H
#define ASTREA_EXPLORER_LAUNCH_POLICY_CORE_H
#include "backend_protocol_core.h"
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
ExplorerCoreString explorer_launch_error(bool valid, bool missing);
#ifdef __cplusplus
}
#endif
#endif
