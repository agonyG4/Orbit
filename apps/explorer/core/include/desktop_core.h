#ifndef ASTREA_EXPLORER_DESKTOP_CORE_H
#define ASTREA_EXPLORER_DESKTOP_CORE_H
#include "explorer_core.h"
#ifdef __cplusplus
extern "C" {
#endif

/* Calls are synchronous. All input descriptors and UTF-8 ranges must remain
 * readable/aligned for the call; outputs must be writable and nonoverlapping.
 * Snapshots own their strings and arrays until their matching free. No mutable
 * access may race with a call/free. Status codes are ExplorerCoreStatus;
 * PANIC is fatal, INVALID_INPUT includes rejected MIME updates. */
typedef struct ExplorerDesktopApplication {
    ExplorerCoreString id, name, icon, path, exec, kind;
    ExplorerCoreStringList mime_types;
    bool hidden, no_display;
} ExplorerDesktopApplication;
typedef struct ExplorerXdgPaths {
    ExplorerCoreString home, config_home, data_home, state_home, cache_home, current_desktop;
    ExplorerCoreStringList config_dirs, data_dirs;
} ExplorerXdgPaths;
typedef struct ExplorerDesktopCatalog ExplorerDesktopCatalog;
typedef struct ExplorerMimePathSelection ExplorerMimePathSelection;
typedef struct ExplorerDesktopDiscovery ExplorerDesktopDiscovery;
typedef struct ExplorerDesktopStrings ExplorerDesktopStrings;
typedef struct ExplorerXdgSnapshot ExplorerXdgSnapshot;
typedef struct ExplorerDesktopApplicationList {
    const ExplorerDesktopApplication *items;
    size_t len;
} ExplorerDesktopApplicationList;
typedef struct ExplorerDesktopStringList {
    ExplorerCoreStringList values;
    const bool *desktop_specific;
} ExplorerDesktopStringList;

/* lookup_keys may be empty to use entry IDs; otherwise it preserves QHash
 * lookup keys independently from the returned application.id field. */
int32_t explorer_desktop_catalog_import(const ExplorerDesktopApplication *items, size_t count,
                                       ExplorerCoreStringList lookup_keys, ExplorerDesktopCatalog **out);
int32_t explorer_desktop_build(ExplorerCoreStringList roots, ExplorerDesktopCatalog **out);
int32_t explorer_desktop_read(ExplorerCoreString path, ExplorerCoreStringList roots,
                              ExplorerDesktopCatalog **out);
int32_t explorer_desktop_resolve(ExplorerCoreString id, const ExplorerDesktopCatalog *catalog,
                                 ExplorerCoreStringList roots, ExplorerDesktopCatalog **out);
ExplorerDesktopApplicationList explorer_desktop_catalog_view(const ExplorerDesktopCatalog *catalog);
void explorer_desktop_catalog_free(ExplorerDesktopCatalog *catalog);
ExplorerDesktopDiscovery *explorer_desktop_discovery_new(void);
void explorer_desktop_discovery_free(ExplorerDesktopDiscovery *state);
int32_t explorer_desktop_discovery_request(ExplorerDesktopDiscovery *state, bool thread_running,
                                          bool *accepted, uint64_t *generation);
int32_t explorer_desktop_discovery_accept(ExplorerDesktopDiscovery *state, uint64_t generation,
                                          bool *accepted);
bool explorer_desktop_discovery_ready(const ExplorerDesktopDiscovery *state);
int32_t explorer_desktop_usable(ExplorerCoreString kind, ExplorerCoreString exec, bool hidden,
                                bool *out);
int32_t explorer_desktop_normalize_id(ExplorerCoreString value, ExplorerCoreBytes *out);
int32_t explorer_desktop_id_from_path(ExplorerCoreString path, ExplorerCoreStringList roots,
                                      ExplorerCoreBytes *out);

int32_t explorer_xdg_environment(ExplorerCoreStringList names, ExplorerCoreStringList values,
                                 ExplorerCoreString fallback_home, ExplorerXdgSnapshot **out);
ExplorerXdgPaths explorer_xdg_view(const ExplorerXdgSnapshot *snapshot);
void explorer_xdg_free(ExplorerXdgSnapshot *snapshot);
/* operation: 0=application roots, 1=desktop names, 2=MIME search locations. */
int32_t explorer_xdg_expand(ExplorerXdgPaths paths, int32_t operation,
                            ExplorerDesktopStrings **out);
ExplorerDesktopStringList explorer_desktop_strings_view(const ExplorerDesktopStrings *strings);
void explorer_desktop_strings_free(ExplorerDesktopStrings *strings);

int32_t explorer_mime_query(ExplorerCoreString mime, ExplorerCoreStringList paths,
                            const ExplorerDesktopCatalog *catalog, bool defaults,
                            ExplorerDesktopStrings **out);
int32_t explorer_mime_path_selection_new(ExplorerCoreUtf16String value,
                                         ExplorerMimePathSelection **out);
bool explorer_mime_path_selection_is_explicit(const ExplorerMimePathSelection *selection);
void explorer_mime_path_selection_free(ExplorerMimePathSelection *selection);
int32_t explorer_mime_valid_default(ExplorerCoreString mime, ExplorerCoreString id,
                                    const ExplorerDesktopCatalog *catalog, bool *out);
/* Caller must read current contents under its existing QLockFile, then atomically
 * write this prepared output before releasing the same lock. Bytes use the
 * existing explorer_core_bytes_free allocator contract. */
int32_t explorer_mime_update(ExplorerCoreString contents, ExplorerCoreString mime,
                             ExplorerCoreString id, const ExplorerDesktopCatalog *catalog,
                             ExplorerCoreBytes *out);
int32_t explorer_mime_prepare_directory(ExplorerCoreString path);
/* The caller must hold the QLockFile throughout the update. */
int32_t explorer_mime_update_file(ExplorerCoreString path, ExplorerCoreString mime,
                                  ExplorerCoreString id, const ExplorerDesktopCatalog *catalog);

#ifdef __cplusplus
}
#endif
#endif
