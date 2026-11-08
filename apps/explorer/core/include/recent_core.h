#ifndef ASTREA_EXPLORER_RECENT_CORE_H
#define ASTREA_EXPLORER_RECENT_CORE_H

#include "explorer_core.h"

#ifdef __cplusplus
extern "C" {
#endif

/* All input byte ranges are borrowed UTF-8 for the duration of a call.
 * Non-null descriptors/arrays must be aligned, readable and match their lengths.
 * Outputs must be writable and may not overlap input or state allocations.
 * Calls return ExplorerCoreStatus; PANIC is fatal. No callback may throw or
 * reenter the same state. Returned owned objects must be freed exactly once. */
typedef struct ExplorerRecentRecord {
    ExplorerCoreString file_name, path, file_url, kind, preview_url, icon_name, source,
        modified_iso;
    int64_t size, modified_ms, last_accessed;
    bool is_dir, executable, hidden, has_modified, has_file_url, has_preview_url, native_preview;
} ExplorerRecentRecord;

typedef struct ExplorerRecentDesktop {
    ExplorerCoreString path, name, icon;
} ExplorerRecentDesktop;

/* Callback outputs are borrowed until the next invocation of that callback or
 * the end of load. Rust copies them immediately. INVALID_INPUT means no match.
 * The context is borrowed synchronously; no Rust task retains it after load. */
typedef struct ExplorerRecentPlatform {
    void *context;
    int32_t (*resolve_desktop)(void *, ExplorerCoreString, ExplorerCoreStringList,
                               ExplorerRecentDesktop *);
    int32_t (*local_path)(void *, ExplorerCoreString, ExplorerCoreString *);
    int64_t (*timestamp)(void *, ExplorerCoreString);
} ExplorerRecentPlatform;

typedef struct ExplorerRecentRecords ExplorerRecentRecords;
typedef struct ExplorerRecentRecordList {
    const ExplorerRecentRecord *items;
    size_t len;
} ExplorerRecentRecordList;
typedef struct ExplorerRecentKey {
    ExplorerCoreString path, source;
    int64_t last_accessed;
} ExplorerRecentKey;
typedef struct ExplorerRecentIndices {
    size_t *items;
    size_t len;
} ExplorerRecentIndices;

int32_t explorer_recent_load(ExplorerCoreString finder, ExplorerCoreString launch,
                             ExplorerCoreString xbel, int32_t limit,
                             ExplorerRecentPlatform platform, ExplorerRecentRecords **out);
int32_t explorer_recent_access_fallback(ExplorerCoreString path, ExplorerCoreString name,
                                        ExplorerCoreString suffix, bool is_dir,
                                        bool executable, int64_t size,
                                        ExplorerRecentRecords **out);
/* Views remain valid until records_free; snapshots are independent of Qt state. */
ExplorerRecentRecordList explorer_recent_records_view(const ExplorerRecentRecords *records);
void explorer_recent_records_free(ExplorerRecentRecords *records);
/* Selection indices refer to the supplied array and preserve each entire Qt
 * DirectoryEntry, including metadata outside the persisted Recent format. */
int32_t explorer_recent_merge(const ExplorerRecentKey *keys, size_t count, int32_t limit,
                              bool finder_only, ExplorerRecentIndices *out);
void explorer_recent_indices_free(ExplorerRecentIndices indices);
int32_t explorer_recent_serialize(const ExplorerRecentRecord *records, size_t count,
                                  ExplorerCoreBytes *out);

typedef struct ExplorerRecentState ExplorerRecentState;
enum ExplorerRecentEvent {
    EXPLORER_RECENT_BEGIN_LOAD,
    EXPLORER_RECENT_CANCEL_LOAD,
    EXPLORER_RECENT_ACCEPT_LOAD,
    EXPLORER_RECENT_SCHEDULE_SAVE,
    EXPLORER_RECENT_FINISH_SAVE,
    EXPLORER_RECENT_INSPECT
};
typedef struct ExplorerRecentTransition {
    /* begin: request ID; schedule: generation; finish: next queued generation (0
     * if idle); inspect: newest persistence generation. */
    uint64_t value;
    bool accepted, dispatch, loading;
} ExplorerRecentTransition;
ExplorerRecentState *explorer_recent_state_new(void);
void explorer_recent_state_free(ExplorerRecentState *state);
/* One owning Qt thread serializes transitions. Cancellation rejects completion
 * without invalidating other loads; pending saves coalesce to the newest one. */
int32_t explorer_recent_transition(ExplorerRecentState *state, int32_t event, uint64_t id,
                                   ExplorerRecentTransition *out);

#ifdef __cplusplus
}
#endif
#endif
