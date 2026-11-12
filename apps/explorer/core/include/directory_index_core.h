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
/* Stable metadata field identifiers and Qt role ids. The model enum refers to
 * these role values so the Rust planner is the sole field-to-role policy. */
enum ExplorerDirectoryMetadataFieldId
{
    EXPLORER_DIRECTORY_FIELD_FILE_NAME = 1,
    EXPLORER_DIRECTORY_FIELD_FILE_URL,
    EXPLORER_DIRECTORY_FIELD_FILE_IS_DIR,
    EXPLORER_DIRECTORY_FIELD_FILE_EXECUTABLE,
    EXPLORER_DIRECTORY_FIELD_FILE_HIDDEN,
    EXPLORER_DIRECTORY_FIELD_FILE_SIZE,
    EXPLORER_DIRECTORY_FIELD_FILE_MODIFIED,
    EXPLORER_DIRECTORY_FIELD_FILE_KIND,
    EXPLORER_DIRECTORY_FIELD_FILE_PREVIEW_URL,
    EXPLORER_DIRECTORY_FIELD_FILE_REMOTE,
    EXPLORER_DIRECTORY_FIELD_FILE_METADATA_LIMITED,
    EXPLORER_DIRECTORY_FIELD_FILE_FILESYSTEM,
    EXPLORER_DIRECTORY_FIELD_LAST_ACCESSED,
    EXPLORER_DIRECTORY_FIELD_RECENT_SOURCE,
    EXPLORER_DIRECTORY_FIELD_FILE_ICON_NAME,
    EXPLORER_DIRECTORY_FIELD_FILE_ICON_NAMES,
    EXPLORER_DIRECTORY_FIELD_FILE_ICON_FILE_URL,
    EXPLORER_DIRECTORY_FIELD_FILE_ICON_FILE_VERSION,
    EXPLORER_DIRECTORY_FIELD_FILE_EMBLEM_NAMES,
    EXPLORER_DIRECTORY_FIELD_FILE_ICON_METADATA_READY,
    EXPLORER_DIRECTORY_FIELD_FILE_IS_SYMLINK,
    EXPLORER_DIRECTORY_FIELD_FILE_SYMLINK_BROKEN,
    EXPLORER_DIRECTORY_METADATA_FIELD_COUNT = 22
};
enum ExplorerDirectoryMetadataRoleId
{
    EXPLORER_DIRECTORY_ROLE_FILE_NAME = 257,
    EXPLORER_DIRECTORY_ROLE_FILE_URL = 259,
    EXPLORER_DIRECTORY_ROLE_FILE_IS_DIR = 260,
    EXPLORER_DIRECTORY_ROLE_FILE_EXECUTABLE = 261,
    EXPLORER_DIRECTORY_ROLE_FILE_HIDDEN = 262,
    EXPLORER_DIRECTORY_ROLE_FILE_SIZE = 263,
    EXPLORER_DIRECTORY_ROLE_FILE_MODIFIED = 264,
    EXPLORER_DIRECTORY_ROLE_FILE_KIND = 265,
    EXPLORER_DIRECTORY_ROLE_FILE_PREVIEW_URL = 266,
    EXPLORER_DIRECTORY_ROLE_FILE_REMOTE = 267,
    EXPLORER_DIRECTORY_ROLE_FILE_METADATA_LIMITED = 268,
    EXPLORER_DIRECTORY_ROLE_FILE_FILESYSTEM = 269,
    EXPLORER_DIRECTORY_ROLE_LAST_ACCESSED = 270,
    EXPLORER_DIRECTORY_ROLE_RECENT_SOURCE = 271,
    EXPLORER_DIRECTORY_ROLE_FILE_ICON_NAME = 272,
    EXPLORER_DIRECTORY_ROLE_FILE_ICON_NAMES = 273,
    EXPLORER_DIRECTORY_ROLE_FILE_ICON_FILE_URL = 274,
    EXPLORER_DIRECTORY_ROLE_FILE_ICON_FILE_VERSION = 275,
    EXPLORER_DIRECTORY_ROLE_FILE_EMBLEM_NAMES = 276,
    EXPLORER_DIRECTORY_ROLE_FILE_ICON_METADATA_READY = 277,
    EXPLORER_DIRECTORY_ROLE_FILE_IS_SYMLINK = 278,
    EXPLORER_DIRECTORY_ROLE_FILE_SYMLINK_BROKEN = 279
};
typedef struct ExplorerDirectoryMetadataFieldPatch
{
    int32_t field;
    int32_t role;
} ExplorerDirectoryMetadataFieldPatch;
typedef struct ExplorerDirectoryEntryField
{
    int32_t field;
} ExplorerDirectoryEntryField;
enum ExplorerDirectoryEntryFieldId
{
    EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_NAME = 1,
    EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_PATH,
    EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_URL,
    EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_IS_DIR,
    EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_EXECUTABLE,
    EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_HIDDEN,
    EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_SIZE,
    EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_MODIFIED,
    EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_KIND,
    EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_PREVIEW_URL,
    EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_PREVIEW_TIER,
    EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_REMOTE,
    EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_METADATA_LIMITED,
    EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_FILESYSTEM,
    EXPLORER_DIRECTORY_ENTRY_FIELD_LAST_ACCESSED,
    EXPLORER_DIRECTORY_ENTRY_FIELD_RECENT_SOURCE,
    EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_ICON_NAME,
    EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_ICON_NAMES,
    EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_ICON_FILE_URL,
    EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_ICON_FILE_VERSION,
    EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_EMBLEM_NAMES,
    EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_ICON_METADATA_READY,
    EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_IS_SYMLINK,
    EXPLORER_DIRECTORY_ENTRY_FIELD_FILE_SYMLINK_BROKEN,
    EXPLORER_DIRECTORY_ENTRY_FIELD_TRASH_ITEM_ID,
    EXPLORER_DIRECTORY_ENTRY_FIELD_TRASH_INFO_PATH,
    EXPLORER_DIRECTORY_ENTRY_FIELD_TRASH_LOCATION_ID,
    EXPLORER_DIRECTORY_ENTRY_FIELD_TRASH_ORIGINAL_PATH,
    EXPLORER_DIRECTORY_ENTRY_FIELD_TRASH_DELETION_DATE,
    EXPLORER_DIRECTORY_ENTRY_FIELD_TRASH_MOUNT_TOPDIR,
    EXPLORER_DIRECTORY_ENTRY_FIELD_TRASH_AVAILABLE,
    EXPLORER_DIRECTORY_ENTRY_FIELD_TRASH_ORPHAN_STATE,
    EXPLORER_DIRECTORY_ENTRY_FIELD_COUNT = 32
};
typedef struct ExplorerDirectoryKey
{
    const uint16_t *data;
    size_t len;
} ExplorerDirectoryKey;
/* Selects present DirectoryEntry fields in canonical order, preserving Qt's
 * absent-field defaults in the adapter. Path inclusion is the exact non-empty
 * UTF-16 check used by entriesFromVariantList; code units are not validated. */
int32_t explorer_directory_entry_field_plan(const ExplorerCoreString *keys, size_t count,
                                            ExplorerDirectoryKey file_path, bool *include,
                                            ExplorerDirectoryEntryField *output,
                                            size_t output_capacity, size_t *output_len);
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
/* Structural transaction guard spans Qt begin/end notifications. Reads remain
 * available; mutation admission gates reject reentrant writes while active. */
bool explorer_directory_begin_structural_change(ExplorerDirectoryIndex *state);
void explorer_directory_end_structural_change(ExplorerDirectoryIndex *state);
bool explorer_directory_is_structural_change(const ExplorerDirectoryIndex *state);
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
/* Selects the supported metadata fields present in the input keys, in the
 * model's canonical patch/role order. Unknown or unsupported keys are ignored.
 * Output capacity must fit the supported-field count. */
int32_t explorer_directory_metadata_patch_plan(const ExplorerCoreString *keys, size_t count,
                                               ExplorerDirectoryMetadataFieldPatch *output,
                                               size_t output_capacity, size_t *output_len);
#ifdef __cplusplus
}
#endif
#endif
