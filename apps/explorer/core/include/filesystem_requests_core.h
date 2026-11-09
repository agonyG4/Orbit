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
typedef struct ExplorerNetworkAddress {
    ExplorerCoreString prefix;
    ExplorerCoreString address;
} ExplorerNetworkAddress;
/* The address borrows the input bytes; the prefix has static lifetime. */
ExplorerNetworkAddress explorer_network_address(ExplorerCoreString input);

typedef struct ExplorerNetworkRequests {
    uint64_t probe;
    uint64_t mount;
    uint64_t probe_epoch;
    bool mount_reserved;
} ExplorerNetworkRequests;
enum ExplorerNetworkCompletion {
    EXPLORER_NETWORK_IGNORE,
    EXPLORER_NETWORK_SHOW_DIALOG,
    EXPLORER_NETWORK_BROWSE,
    EXPLORER_NETWORK_CONNECTED,
    EXPLORER_NETWORK_FAILED,
};
uint64_t explorer_network_begin_probe(ExplorerNetworkRequests *state);
void explorer_network_bind_probe(ExplorerNetworkRequests *state, uint64_t epoch, uint64_t id);
bool explorer_network_reserve_mount(ExplorerNetworkRequests *state);
void explorer_network_bind_mount(ExplorerNetworkRequests *state, uint64_t id);
/* Consumes a matching request once. Call on the owning UI thread. */
uint8_t explorer_network_complete(ExplorerNetworkRequests *state, uint64_t id,
                                  ExplorerCoreString operation, bool ok, double mount_count);
#ifdef __cplusplus
}
#endif
#endif
