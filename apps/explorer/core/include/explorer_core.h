#ifndef ASTREA_EXPLORER_CORE_H
#define ASTREA_EXPLORER_CORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ExplorerCoreState ExplorerCoreState;

/* State calls are serialized on the owning UI thread. Non-null pointers must
 * refer to live, correctly aligned allocations; array ranges must be readable
 * for the supplied count. No caller may concurrently mutate or free a state. */
enum ExplorerCoreStatus { EXPLORER_CORE_OK = 0, EXPLORER_CORE_INVALID_INPUT = 1, EXPLORER_CORE_PANIC = 2 };

/* Input bytes are borrowed during the call and must be UTF-8. Null is valid only with len 0.
 * Returned views stay valid until the next state mutation or state destruction.
 * They may be passed back as inputs; mutators copy inputs before changing state. */
typedef struct ExplorerCoreString
{
    const uint8_t *data;
    size_t len;
} ExplorerCoreString;

typedef struct ExplorerCoreUtf16String
{
    const uint16_t *data;
    size_t len;
} ExplorerCoreUtf16String;

typedef struct ExplorerCoreRow
{
    ExplorerCoreString name;
    ExplorerCoreString path;
} ExplorerCoreRow;

/* Returns null if construction fails. Mutators return ExplorerCoreStatus.
 * A panic status must be treated as fatal: state may have been partially changed. */
ExplorerCoreState *explorer_core_state_new(void);
/* Frees one state allocation. The caller must invoke this exactly once. */
void explorer_core_state_free(ExplorerCoreState *state);
/* Replaces row identities. Reconcile applies a pending selection before repairing the old selection. */
int32_t explorer_core_set_rows(ExplorerCoreState *state, const ExplorerCoreRow *rows, size_t count);
int32_t explorer_core_clear(ExplorerCoreState *state);
int32_t explorer_core_select_all(ExplorerCoreState *state);
int32_t explorer_core_select_name(ExplorerCoreState *state, ExplorerCoreString name);
int32_t explorer_core_select_path(ExplorerCoreState *state, ExplorerCoreString path);
int32_t explorer_core_remove_paths(ExplorerCoreState *state, const ExplorerCoreString *paths, size_t count);
int32_t explorer_core_select(ExplorerCoreState *state, ExplorerCoreString name, intptr_t index, bool ctrl,
                             bool shift, bool preserve);
int32_t explorer_core_prepare_drag(ExplorerCoreState *state, ExplorerCoreString name, intptr_t index);
int32_t explorer_core_reconcile(ExplorerCoreState *state);
int32_t explorer_core_select_when_available(ExplorerCoreState *state, ExplorerCoreString path);
ExplorerCoreString explorer_core_pending_path(const ExplorerCoreState *state);
typedef bool (*ExplorerCoreResourceFolderCompare)(void *context, ExplorerCoreString pending,
                                                   ExplorerCoreString folder);
int32_t explorer_core_discard_pending_outside(ExplorerCoreState *state, ExplorerCoreString folder,
                                              ExplorerCoreResourceFolderCompare compare, void *context);
bool explorer_core_is_name_selected(const ExplorerCoreState *state, ExplorerCoreString name);
bool explorer_core_is_path_selected(const ExplorerCoreState *state, ExplorerCoreString path);
size_t explorer_core_selected_count(const ExplorerCoreState *state);
size_t explorer_core_selected_files_count(const ExplorerCoreState *state);
ExplorerCoreString explorer_core_selected_path(const ExplorerCoreState *state, size_t index);
ExplorerCoreString explorer_core_selected_name(const ExplorerCoreState *state, size_t index);
ExplorerCoreString explorer_core_selected_file(const ExplorerCoreState *state);
intptr_t explorer_core_last_selected_index(const ExplorerCoreState *state);
/* Commits the last adapter snapshot and returns change bits: 1=file, 2=files,
 * 4=paths, 8=anchor index. All four fields are committed before the caller emits signals. */
int32_t explorer_core_publish_snapshot(ExplorerCoreState *state, ExplorerCoreUtf16String file,
                                        const ExplorerCoreUtf16String *files, size_t file_count,
                                        const ExplorerCoreUtf16String *paths, size_t path_count,
                                        intptr_t index, uint32_t *changes);

/* Thumbnail policy handles own independent state, including after clone. Calls
 * on each handle must be serialized; separate clones may run on separate threads.
 * Inputs use the readable UTF-8 string contract above. Outputs must be writable
 * and must not overlap the handle or its input ranges. Functions return
 * ExplorerCoreStatus; INVALID_INPUT also denotes an ordinary rejected policy
 * operation or malformed JSON. PANIC is fatal: discard the affected state.
 * Output allocations are transferred only on success. Days use QDate Julian
 * days; INT64_MIN denotes an invalid date. */
typedef struct ExplorerThumbnailPolicy ExplorerThumbnailPolicy;
typedef struct ExplorerThumbnailRoots ExplorerThumbnailRoots;
typedef struct ExplorerCoreBytes { uint8_t *data; size_t len; } ExplorerCoreBytes;
typedef struct ExplorerCoreStringList { const ExplorerCoreString *items; size_t len; } ExplorerCoreStringList;

int32_t explorer_thumbnail_policy_new(const ExplorerCoreString *defaults, size_t count,
                                     ExplorerCoreString home, ExplorerThumbnailPolicy **out);
int32_t explorer_thumbnail_policy_clone(const ExplorerThumbnailPolicy *state, ExplorerThumbnailPolicy **out);
void explorer_thumbnail_policy_free(ExplorerThumbnailPolicy *state);
/* load replaces state only when the entire envelope is valid. JSON is capped
 * at 1 MiB. Filesystem I/O, atomic replacement and permissions belong to Qt. */
int32_t explorer_thumbnail_policy_load(ExplorerThumbnailPolicy *state, ExplorerCoreString json);
int32_t explorer_thumbnail_policy_save(const ExplorerThumbnailPolicy *state, ExplorerCoreBytes *out);
int32_t explorer_thumbnail_policy_load_file(ExplorerThumbnailPolicy *state, ExplorerCoreString path);
int32_t explorer_thumbnail_policy_save_file(const ExplorerThumbnailPolicy *state, ExplorerCoreString path);
/* Free a successful save's unchanged buffer exactly once. */
void explorer_core_bytes_free(ExplorerCoreBytes bytes);
int32_t explorer_thumbnail_policy_record_visit(ExplorerThumbnailPolicy *state, ExplorerCoreString path,
                                              int64_t day);
int32_t explorer_thumbnail_policy_set_mode(ExplorerThumbnailPolicy *state, ExplorerCoreString path, int32_t mode);
int32_t explorer_thumbnail_policy_mode(const ExplorerThumbnailPolicy *state, ExplorerCoreString path, int32_t *out);
int32_t explorer_thumbnail_policy_should_prepare(ExplorerThumbnailPolicy *state, ExplorerCoreString path,
                                                int64_t today, bool *out);
/* Returns an owned batch snapshot, independent of subsequent policy mutations.
 * All descriptors/bytes returned by view remain valid until roots_free. */
int32_t explorer_thumbnail_policy_roots(ExplorerThumbnailPolicy *state, int64_t today,
                                       ExplorerThumbnailRoots **out);
ExplorerCoreStringList explorer_thumbnail_roots_view(const ExplorerThumbnailRoots *roots);
void explorer_thumbnail_roots_free(ExplorerThumbnailRoots *roots);

#ifdef __cplusplus
}
#endif

#endif
