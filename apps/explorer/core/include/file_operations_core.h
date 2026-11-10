#ifndef ASTREA_EXPLORER_FILE_OPERATIONS_CORE_H
#define ASTREA_EXPLORER_FILE_OPERATIONS_CORE_H
#include "explorer_core.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Owning UI thread only; calls/free serialized. Inputs are readable/aligned
 * borrowed UTF-8/array ranges for the call; outputs separate/writable. Snapshots
 * own all returned views independently of state/input lifetime. Invalid ABI
 * descriptors do not mutate state or transfer output. PANIC is fatal. */
typedef struct ExplorerFileOps ExplorerFileOps;
typedef struct ExplorerFileOpsSnapshot ExplorerFileOpsSnapshot;
typedef struct ExplorerFileItem
{
    ExplorerCoreString source, target, status, code, error;
} ExplorerFileItem;
typedef struct ExplorerFileResult
{
    uint64_t id;
    bool ok;
    ExplorerCoreString mode, destination;
    int32_t done, total, percent;
    ExplorerCoreString code, error, state;
    const ExplorerFileItem *items;
    size_t item_count;
} ExplorerFileResult;
typedef struct ExplorerFileRequest
{
    ExplorerCoreStringList sources;
    ExplorerCoreString destination, mode, policy, rename, progress_mode;
} ExplorerFileRequest;
typedef struct ExplorerFileProbe
{
    ExplorerCoreString name;
    bool exists;
} ExplorerFileProbe;
enum ExplorerFileOpsOperation
{
    EXPLORER_FILES_READ,
    EXPLORER_FILES_SELECTION,
    EXPLORER_FILES_COPY,
    EXPLORER_FILES_CUT,
    EXPLORER_FILES_PASTE,
    EXPLORER_FILES_TRANSFER,
    EXPLORER_FILES_CLIPBOARD_READ,
    EXPLORER_FILES_PROBED,
    EXPLORER_FILES_BOUND,
    EXPLORER_FILES_CANCEL,
    EXPLORER_FILES_RENAME,
    EXPLORER_FILES_RESOLVE,
    EXPLORER_FILES_CANCEL_CONFLICT,
    EXPLORER_FILES_PROGRESS,
    EXPLORER_FILES_FINISHED,
    EXPLORER_FILES_FAILED,
    EXPLORER_FILES_PROBE_FILESYSTEM
};
typedef struct ExplorerFileOpsInput
{
    uint64_t id, epoch;
    ExplorerCoreStringList paths;
    ExplorerCoreString text, destination, mode, policy;
    const ExplorerFileProbe *probes;
    size_t probe_count;
    int32_t done, total, percent;
    ExplorerFileResult result;
} ExplorerFileOpsInput;
enum ExplorerFileOpsText
{
    EXPLORER_FILES_CLIPBOARD_MODE,
    EXPLORER_FILES_FILENAME,
    EXPLORER_FILES_STATUS,
    EXPLORER_FILES_ERROR,
    EXPLORER_FILES_DESTINATION,
    EXPLORER_FILES_MODE,
    EXPLORER_FILES_STATE,
    EXPLORER_FILES_PENDING_RENAME,
    EXPLORER_FILES_TEXT_COUNT
};
enum ExplorerFileOpsEffect
{
    EXPLORER_FILES_CLIPBOARD_CHANGED,
    EXPLORER_FILES_SYNC_CLIPBOARD,
    EXPLORER_FILES_STATE_CHANGED,
    EXPLORER_FILES_CONFLICT_CHANGED,
    EXPLORER_FILES_READ_CLIPBOARD,
    EXPLORER_FILES_PROBE,
    EXPLORER_FILES_START,
    EXPLORER_FILES_CANCEL_BACKEND,
    EXPLORER_FILES_PASTE_IMAGE,
    EXPLORER_FILES_COMPLETE
};
typedef struct ExplorerFileOpsView
{
    uint64_t epoch, clipboard_revision, request_id;
    bool accepted, running, conflict_visible;
    double progress;
    int32_t percent, done, total;
    ExplorerCoreString text[EXPLORER_FILES_TEXT_COUNT];
    ExplorerCoreStringList clipboard, conflicts;
    const ExplorerFileItem *items;
    size_t item_count;
    const int32_t *effects;
    size_t effect_count;
    ExplorerFileRequest request;
    uint64_t cancel_id;
    ExplorerCoreString image_destination;
    ExplorerFileResult completed;
} ExplorerFileOpsView;
ExplorerFileOps *explorer_file_ops_new(bool has_clipboard);
void explorer_file_ops_free(ExplorerFileOps *state);
/* SELECTION/CLIPBOARD_READ use paths; READ is side-effect free. PASTE/TRANSFER
 * use destination/policy (+paths/mode for transfer). RENAME/RESOLVE/FAILED use
 * text. PROGRESS uses id/done/total/percent/text(filename). FINISHED uses id and
 * result. PROBED returns one native observation per requested source in order.
 * CLIPBOARD_READ/PROBED/PROBE_FILESYSTEM/BOUND must echo the effect epoch; obsolete continuations
 * are no-ops. BOUND id=0 is refusal. Replies require an active nonzero ID.
 * State commits before effects; dispatch operation effects only at current epoch,
 * clipboard effects only at current clipboard_revision. COMPLETE is detached and
 * remains deliverable after reentrant starts. Each success owns one snapshot. */
int32_t explorer_file_ops_apply(ExplorerFileOps *state, int32_t operation,
                                const ExplorerFileOpsInput *input, ExplorerFileOpsSnapshot **out);
ExplorerFileOpsView explorer_file_ops_view(const ExplorerFileOpsSnapshot *snapshot);
void explorer_file_ops_snapshot_free(ExplorerFileOpsSnapshot *snapshot);
/* Native Linux filename comparison when by_name, Qt-compatible lexical path
 * comparison otherwise. Identifier input is borrowed, output separate/writable. */
int32_t explorer_file_ops_cut_query(const ExplorerFileOps *state, ExplorerCoreString text,
                                    bool by_name, bool *out);
#ifdef __cplusplus
}
#endif
#endif
