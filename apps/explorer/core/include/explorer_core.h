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
/* Replaces row identity data only; call reconcile separately if no pending selection takes priority. */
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
bool explorer_core_has_path(const ExplorerCoreState *state, ExplorerCoreString path);
bool explorer_core_is_name_selected(const ExplorerCoreState *state, ExplorerCoreString name);
bool explorer_core_is_path_selected(const ExplorerCoreState *state, ExplorerCoreString path);
size_t explorer_core_selected_count(const ExplorerCoreState *state);
size_t explorer_core_selected_files_count(const ExplorerCoreState *state);
ExplorerCoreString explorer_core_selected_path(const ExplorerCoreState *state, size_t index);
ExplorerCoreString explorer_core_selected_name(const ExplorerCoreState *state, size_t index);
ExplorerCoreString explorer_core_selected_file(const ExplorerCoreState *state);
intptr_t explorer_core_last_selected_index(const ExplorerCoreState *state);

#ifdef __cplusplus
}
#endif

#endif
