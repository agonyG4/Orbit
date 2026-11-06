#ifndef ASTREA_EXPLORER_DEVICE_CORE_H
#define ASTREA_EXPLORER_DEVICE_CORE_H
#include "explorer_core.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Synchronous owning-thread calls; no concurrent calls/free. Inputs are readable
 * UTF-8 for the call, outputs separate/writable. Snapshots own every returned
 * view independently of state/input lifetime. Invalid ABI input does not mutate
 * state or transfer allocations. PANIC is fatal. */
typedef struct ExplorerDevice ExplorerDevice;
typedef struct ExplorerDeviceSnapshot ExplorerDeviceSnapshot;
enum ExplorerDeviceOperation
{
    EXPLORER_DEVICE_READ,
    EXPLORER_DEVICE_REFRESH,
    EXPLORER_DEVICE_MOUNT,
    EXPLORER_DEVICE_UNMOUNT,
    EXPLORER_DEVICE_REMOUNT,
    EXPLORER_DEVICE_BOUND,
    EXPLORER_DEVICE_ROWS_READY,
    EXPLORER_DEVICE_OPERATION_READY,
    EXPLORER_DEVICE_FAILED,
    EXPLORER_DEVICE_TOGGLE_AUTO,
    EXPLORER_DEVICE_SET_AUTO_JSON
};
typedef struct ExplorerDeviceInput
{
    uint64_t id, epoch;
    ExplorerCoreString path, target, text, mount_path, message;
    bool enabled, automatic, open_after, ok;
} ExplorerDeviceInput;
enum ExplorerDeviceText
{
    EXPLORER_DEVICE_ERROR,
    EXPLORER_DEVICE_OPERATION_PATH,
    EXPLORER_DEVICE_OPERATION_TYPE,
    EXPLORER_DEVICE_OPERATION_TARGET,
    EXPLORER_DEVICE_LAST_MOUNT,
    EXPLORER_DEVICE_LAST_UNMOUNT,
    EXPLORER_DEVICE_OPERATION_ERROR,
    EXPLORER_DEVICE_AUTO_JSON,
    EXPLORER_DEVICE_TEXT_COUNT
};
enum ExplorerDeviceEffect
{
    EXPLORER_DEVICE_ERROR_CHANGED,
    EXPLORER_DEVICE_LOADING_CHANGED,
    EXPLORER_DEVICE_OPERATION_CHANGED,
    EXPLORER_DEVICE_AUTO_CHANGED,
    EXPLORER_DEVICE_ROWS_CHANGED,
    EXPLORER_DEVICE_START,
    EXPLORER_DEVICE_COMPLETE
};
typedef struct ExplorerDeviceView
{
    uint64_t epoch, request;
    bool loading, open_after, accepted;
    ExplorerCoreString text[EXPLORER_DEVICE_TEXT_COUNT];
    const int32_t *effects;
    size_t effect_count;
    /* START backend kind: 0 refresh, 1 mount, 2 unmount, 3 remount. */
    int32_t start_kind;
    ExplorerCoreString start_path;
    bool completed_ok;
    ExplorerCoreString completed_mount, completed_message;
} ExplorerDeviceView;
/* Persisted JSON is forgiving: malformed/non-array becomes []; retain only
 * nonempty strings, deduplicate, sort by Qt's UTF-16 order, compact JSON. */
int32_t explorer_device_new(ExplorerCoreString json, ExplorerDevice **out);
void explorer_device_free(ExplorerDevice *state);
/* REFRESH reserves before notifications. MOUNT/UNMOUNT/REMOUNT use path/target,
 * automatic (mount only), open_after (mount/remount only). BOUND uses START's
 * epoch and returned ID; 0 is refusal and releases the reservation. READY/FAILED
 * only accept a nonzero matching ID of the correct kind. TOGGLE uses text/enable;
 * SET_AUTO_JSON uses text. Successful ROWS_READY authorizes Qt row replacement
 * before effects. State-sensitive effects require a current epoch. ROWS_CHANGED
 * and COMPLETE remain deliverable when callbacks start a subsequent request. */
int32_t explorer_device_apply(ExplorerDevice *state, int32_t operation,
                              const ExplorerDeviceInput *input, ExplorerDeviceSnapshot **out);
ExplorerDeviceView explorer_device_view(const ExplorerDeviceSnapshot *snapshot);
void explorer_device_snapshot_free(ExplorerDeviceSnapshot *snapshot);
int32_t explorer_device_is_auto_mount(const ExplorerDevice *state, ExplorerCoreString id,
                                      bool *out);
/* Shared settings/runtime policy. Free the owned output once with core_bytes_free. */
int32_t explorer_device_canonical_ids(ExplorerCoreString json, ExplorerCoreBytes *out);
#ifdef __cplusplus
}
#endif
#endif
