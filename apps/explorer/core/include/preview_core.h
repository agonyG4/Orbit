#ifndef ASTREA_EXPLORER_PREVIEW_CORE_H
#define ASTREA_EXPLORER_PREVIEW_CORE_H
#include "explorer_core.h"
#ifdef __cplusplus
extern "C"
{
#endif
    /* One owning UI thread. Calls and destruction must be serialized. Inputs are
     * borrowed UTF-8 for the call, including canonical Qt URL keys. Non-null input
     * ranges must be readable/aligned, outputs separate/writable. No Qt callbacks
     * run inside Rust. PANIC is fatal. Invalid ABI descriptors do not mutate state.
     * Snapshots own all returned strings independently of state mutations/free. */
    typedef struct ExplorerPreview ExplorerPreview;
    typedef struct ExplorerPreviewSnapshot ExplorerPreviewSnapshot;
    typedef struct ExplorerPreviewEntry
    {
        ExplorerCoreString path, url, tier;
        int64_t modified, size;
        bool has_url, remote, directory, broken, limited;
    } ExplorerPreviewEntry;
    /* Operation inputs:
     * BEGIN: generation/flag(remote). ENABLE: flag(enabled).
     * VISIBLE: raw first/last/target + current bounded viewport entries.
     * SELECT: path/target + current selected entry, if present.
     * RETRY: current saved viewport entries + selected entry.
     * DISPATCH: current queued entries; reserves a batch before returning it.
     * TAKE: request_id; detaches the completed batch (unknown request is a no-op).
     * ITEM: detached batch snapshot, path/version/status/url/tier/retry fields
     *       and current row. ACK: ITEM snapshot, flag(model update succeeded)
     *       and row refreshed after Qt callbacks. RESUME schedules pending work.
     * STATE reads flags only. CONTEXT also returns saved range/selection/queue.
     * now is Unix milliseconds supplied by Qt. Every successful apply transfers
     * an owned snapshot; free it once after all borrowed views expire. TAKE
     * returns null for an unknown or already completed request. */
    enum ExplorerPreviewOperation
    {
        EXPLORER_PREVIEW_STATE,
        EXPLORER_PREVIEW_CONTEXT,
        EXPLORER_PREVIEW_BEGIN,
        EXPLORER_PREVIEW_ENABLE,
        EXPLORER_PREVIEW_VISIBLE,
        EXPLORER_PREVIEW_SELECT,
        EXPLORER_PREVIEW_RETRY,
        EXPLORER_PREVIEW_DISPATCH,
        EXPLORER_PREVIEW_TAKE,
        EXPLORER_PREVIEW_RESUME,
        EXPLORER_PREVIEW_ITEM,
        EXPLORER_PREVIEW_ACK
    };
    typedef struct ExplorerPreviewInput
    {
        uint64_t generation, request_id;
        int64_t now;
        int32_t first, last, target;
        bool flag;
        ExplorerCoreString path;
        const ExplorerPreviewEntry* entries;
        size_t entry_count;
        /* ITEM borrows a TAKE snapshot; ACK borrows an ITEM snapshot. */
        const ExplorerPreviewSnapshot* snapshot;
        ExplorerCoreString version, status, url, tier;
        bool local_valid, retryable;
        int32_t retry_after;
    } ExplorerPreviewInput;
    typedef struct ExplorerPreviewView
    {
        /* -2 keeps the timer, -1 stops it, >=0 starts it in milliseconds. */
        int32_t dispatch_ms, retry_ms;
        /* Batch generation for DISPATCH/TAKE; current generation otherwise. */
        uint64_t generation, ticket;
        bool remote, enabled, pending, has_batch, has_update;
        int32_t first, last, target;
        ExplorerCoreString selected_path;
        /* CONTEXT: queued paths; DISPATCH/TAKE: batch paths. */
        ExplorerCoreStringList paths;
    } ExplorerPreviewView;
    typedef struct ExplorerPreviewRange
    {
        size_t first, end;
    } ExplorerPreviewRange;
    /* Bounds an inclusive viewport to the model and returns a half-open range. */
    ExplorerPreviewRange explorer_preview_visible_range(int32_t first, int32_t last, size_t count);
    bool explorer_preview_can_apply(const ExplorerPreview* state, uint64_t generation, bool valid_url);
    /* Preview source: 0 none, 1 backend URL, 2 direct image URL. */
    int32_t explorer_preview_kind(bool remote, bool directory, bool broken, bool has_backend_url,
        ExplorerCoreString path, int32_t* out);
    /* Stateless extension check; borrowed UTF-8 input and writable boolean output. */
    int32_t explorer_preview_direct_image(ExplorerCoreString path, bool* out);
    ExplorerPreview* explorer_preview_new(void);
    void explorer_preview_free(ExplorerPreview* state);
    /* Bind a reserved batch ticket to the backend ID before queued completion. */
    int32_t explorer_preview_bind_request(ExplorerPreview* state, uint64_t request_id, uint64_t ticket);
    int32_t explorer_preview_apply(ExplorerPreview* state, int32_t operation,
        const ExplorerPreviewInput* input, ExplorerPreviewSnapshot** out);
    ExplorerPreviewView explorer_preview_view(const ExplorerPreviewSnapshot* snapshot);
    void explorer_preview_snapshot_free(ExplorerPreviewSnapshot* snapshot);
#ifdef __cplusplus
}
#endif
#endif
