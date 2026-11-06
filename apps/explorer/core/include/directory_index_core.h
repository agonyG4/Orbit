#ifndef ASTREA_EXPLORER_DIRECTORY_INDEX_CORE_H
#define ASTREA_EXPLORER_DIRECTORY_INDEX_CORE_H
#include "explorer_core.h"
#ifdef __cplusplus
extern "C" {
#endif
/* UI-thread calls/free must be serialized. Inputs are readable/aligned ranges
 * during the call, outputs separate/writable. Paths are exact QString UTF-16
 * code units, including NUL, BOM and unpaired surrogates; no normalization or
 * Unicode validation. Null ranges are valid only at length zero. PANIC is fatal.
 * Invalid ABI inputs do not mutate state or transfer output allocations. */
typedef struct ExplorerDirectoryIndex ExplorerDirectoryIndex;
typedef struct ExplorerDirectoryReplacement ExplorerDirectoryReplacement;
typedef struct ExplorerDirectoryRows ExplorerDirectoryRows;
typedef struct ExplorerDirectoryKey
{
    const uint16_t *data;
    size_t len;
} ExplorerDirectoryKey;
typedef struct ExplorerDirectoryRowsView
{
    const intptr_t *rows;
    size_t len;
    uint64_t epoch;
} ExplorerDirectoryRowsView;
ExplorerDirectoryIndex *explorer_directory_index_new(void);
void explorer_directory_index_free(ExplorerDirectoryIndex *state);
uint64_t explorer_directory_generation(const ExplorerDirectoryIndex *state);
uint64_t explorer_directory_epoch(const ExplorerDirectoryIndex *state);
size_t explorer_directory_count(const ExplorerDirectoryIndex *state);
/* Cheap gates before preparing native input arrays; plans revalidate on prepare. */
bool explorer_directory_accepts_replace(const ExplorerDirectoryIndex *state, uint64_t generation);
bool explorer_directory_accepts_update(const ExplorerDirectoryIndex *state, uint64_t generation);
/* First live row, including empty keys, or -1. With check_generation, only exact
 * public generation matches qualify. Outputs do not borrow state memory. */
int32_t explorer_directory_find(const ExplorerDirectoryIndex *state, ExplorerDirectoryKey path,
                                uint64_t generation, bool check_generation, intptr_t *out);
/* Prepare owns a fully built replacement before Qt begins its reset. Older
 * public generations return OK/null; equal generations are accepted. Commit is
 * one-shot and requires the original epoch. No Qt callbacks between commit and
 * replacing the native row projection; reads during about-to-reset see old rows. */
int32_t explorer_directory_prepare_replace(const ExplorerDirectoryIndex *state, uint64_t generation,
                                           const ExplorerDirectoryKey *paths, size_t count,
                                           ExplorerDirectoryReplacement **out);
int32_t explorer_directory_commit_replace(ExplorerDirectoryIndex *state,
                                          ExplorerDirectoryReplacement *plan, bool *accepted);
void explorer_directory_replacement_free(ExplorerDirectoryReplacement *plan);
/* kind 0: metadata rows aligned to queries (-1 missing/empty); kind 1: all
 * matching live rows once, descending, including empty keys. Wrong generation
 * returns OK/null. Plans own row arrays independently of later state changes.
 * Metadata consumers must stop when epoch changes, including same-generation
 * resets. Removal commits one planned row inside each Qt remove transaction;
 * each step updates live lookups before rowsRemoved. Compaction happens once at
 * batch end. Nested structural writes must be rejected by the Qt adapter. */
int32_t explorer_directory_plan(const ExplorerDirectoryIndex *state, int32_t kind,
                                uint64_t generation, const ExplorerDirectoryKey *paths,
                                size_t count, ExplorerDirectoryRows **out);
ExplorerDirectoryRowsView explorer_directory_rows_view(const ExplorerDirectoryRows *plan);
int32_t explorer_directory_remove_step(ExplorerDirectoryIndex *state, ExplorerDirectoryRows *plan,
                                       bool *accepted);
void explorer_directory_rows_free(ExplorerDirectoryRows *plan);
#ifdef __cplusplus
}
#endif
#endif
