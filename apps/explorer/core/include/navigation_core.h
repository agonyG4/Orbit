#ifndef ASTREA_EXPLORER_NAVIGATION_CORE_H
#define ASTREA_EXPLORER_NAVIGATION_CORE_H
#include "explorer_core.h"
#ifdef __cplusplus
extern "C" {
#endif

/* State belongs to one Qt thread; calls must be serialized with destruction.
 * Inputs are borrowed readable UTF-8 ranges for the call. Writable outputs
 * must not overlap state/inputs. Functions return ExplorerCoreStatus; PANIC
 * is fatal. Invalid indices/empty paths are successful no-ops, invalid ABI
 * descriptors/operation codes are INVALID_INPUT. */
typedef struct ExplorerNavigation ExplorerNavigation;
typedef struct ExplorerNavigationSnapshot ExplorerNavigationSnapshot;
typedef struct ExplorerNavigationTab {
    int32_t id;
    ExplorerCoreString path;
    ExplorerCoreStringList history;
    int32_t history_index;
} ExplorerNavigationTab;
typedef struct ExplorerNavigationView {
    ExplorerCoreString path;
    ExplorerCoreStringList history;
    int32_t history_index;
    const ExplorerNavigationTab *tabs;
    size_t tab_count;
    int32_t active_index;
    uint64_t epoch;
    const int32_t *effects;
    size_t effect_count;
} ExplorerNavigationView;
enum ExplorerNavigationOperation {
    EXPLORER_NAV_NAVIGATE,
    EXPLORER_NAV_BACK,
    EXPLORER_NAV_FORWARD,
    EXPLORER_NAV_CREATE_TAB,
    EXPLORER_NAV_CLOSE_TAB,
    EXPLORER_NAV_SWITCH_TAB,
    EXPLORER_NAV_MOVE_TAB,
    EXPLORER_NAV_CLOSE_BY_ID,
    EXPLORER_NAV_SWITCH_BY_ID,
    EXPLORER_NAV_INVALIDATE_DISPATCH
};
enum ExplorerNavigationEffect {
    EXPLORER_NAV_CANCEL_REQUEST,
    EXPLORER_NAV_CLEAR_SEARCH,
    EXPLORER_NAV_TABS_CHANGED,
    EXPLORER_NAV_ACTIVE_CHANGED,
    EXPLORER_NAV_HISTORY_CHANGED,
    EXPLORER_NAV_PATH_CHANGED,
    EXPLORER_NAV_LIST
};
ExplorerNavigation *explorer_navigation_new(void);
void explorer_navigation_free(ExplorerNavigation *state);
/* Reads the authoritative live epoch without creating a snapshot. State must
 * be live and accessed on its owning Qt thread, serialized with mutation/free. */
uint64_t explorer_navigation_epoch(const ExplorerNavigation *state);
/* All changes commit before producing effects. The immutable output snapshot
 * owns every returned view until snapshot_free, independently of later state
 * mutations/destruction. Execute effects only while epoch is still current;
 * tab reordering/inactive closes do not supersede content dispatch. */
int32_t explorer_navigation_apply(ExplorerNavigation *state, int32_t operation, int32_t first,
                                  int32_t second, ExplorerCoreString path,
                                  ExplorerNavigationSnapshot **out);
ExplorerNavigationView explorer_navigation_view(const ExplorerNavigationSnapshot *snapshot);
void explorer_navigation_snapshot_free(ExplorerNavigationSnapshot *snapshot);
int32_t explorer_navigation_tab_index(const ExplorerNavigation *state, int32_t id, int32_t *out);

#ifdef __cplusplus
}
#endif
#endif
