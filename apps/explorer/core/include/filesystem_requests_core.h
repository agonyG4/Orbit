#ifndef ASTREA_EXPLORER_FILESYSTEM_REQUESTS_CORE_H
#define ASTREA_EXPLORER_FILESYSTEM_REQUESTS_CORE_H
#include "backend_protocol_core.h"
#ifdef __cplusplus
extern "C" {
#endif
enum ExplorerFilesystemOperation {
    EXPLORER_FS_CREATE = 1,
    EXPLORER_FS_RENAME,
    EXPLORER_FS_SUGGEST,
    EXPLORER_FS_WHICH,
    EXPLORER_FS_PROPERTIES,
    EXPLORER_FS_SHORTCUT,
    EXPLORER_FS_NETWORK_PROBE,
    EXPLORER_FS_APPIMAGE,
    EXPLORER_FS_NETWORK_MOUNT,
    EXPLORER_FS_TRASH,
    EXPLORER_FS_RESTORE,
    EXPLORER_FS_EMPTY,
    EXPLORER_FS_DELETE,
};
ExplorerCoreString explorer_filesystem_operation(uint8_t kind);
ExplorerBackendArguments *explorer_filesystem_arguments(uint8_t kind, ExplorerCoreStringList fixed,
                                                       ExplorerCoreStringList paths,
                                                       ExplorerCoreStringList metadata);
#ifdef __cplusplus
}
#endif
#endif
