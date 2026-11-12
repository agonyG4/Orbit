#ifndef ASTREA_EXPLORER_OPEN_WITH_CORE_H
#define ASTREA_EXPLORER_OPEN_WITH_CORE_H
#include "directory_index_core.h"
#ifdef __cplusplus
extern "C" {
#endif

/* Serialize calls on the Qt thread. Views borrow UTF-16 until mutation or free.
 * The adapter supplies Qt case-folded display names as ordering keys. */
typedef struct ExplorerOpenWith ExplorerOpenWith;
typedef struct ExplorerOpenWithChoice {
    ExplorerDirectoryKey id;
    ExplorerDirectoryKey sort_key;
    bool is_default;
} ExplorerOpenWithChoice;
typedef struct ExplorerOpenWithCatalogChoice {
    ExplorerDirectoryKey lookup_id;
} ExplorerOpenWithCatalogChoice;
typedef struct ExplorerOpenWithRanked {
    size_t index;
    bool is_default;
} ExplorerOpenWithRanked;
typedef struct ExplorerOpenWithView {
    ExplorerDirectoryKey selected;
    ExplorerDirectoryKey error;
    bool busy;
} ExplorerOpenWithView;
ExplorerOpenWith *explorer_open_with_new(void);
void explorer_open_with_free(ExplorerOpenWith *state);
ExplorerOpenWithView explorer_open_with_view(const ExplorerOpenWith *state);
uint64_t explorer_open_with_begin(ExplorerOpenWith *state);
bool explorer_open_with_current(const ExplorerOpenWith *state, uint64_t epoch);
bool explorer_open_with_finish(ExplorerOpenWith *state, uint64_t epoch);
bool explorer_open_with_catalog_ready(const ExplorerOpenWith *state);
void explorer_open_with_set_catalog_ready(ExplorerOpenWith *state, bool ready);
bool explorer_open_with_replace(ExplorerOpenWith *state, const ExplorerOpenWithChoice *choices, size_t len);
bool explorer_open_with_select(ExplorerOpenWith *state, ExplorerDirectoryKey id);
/* Lookup plans preserve the controller's exact, ready-catalog, and path precedence. */
typedef enum ExplorerOpenWithApplicationLookupPlan {
    EXPLORER_OPEN_WITH_EXACT = 0,
    EXPLORER_OPEN_WITH_RESOLVE_SNAPSHOT = 1,
    EXPLORER_OPEN_WITH_NORMALIZED_KEY = 2
} ExplorerOpenWithApplicationLookupPlan;
typedef enum ExplorerOpenWithEntryLookupPlan {
    EXPLORER_OPEN_WITH_EXPLICIT_FILE = 0,
    EXPLORER_OPEN_WITH_CATALOG_KEY = 1,
    EXPLORER_OPEN_WITH_BUILD_FALLBACK = 2
} ExplorerOpenWithEntryLookupPlan;
int32_t explorer_open_with_application_lookup_plan(bool exact_match, bool catalog_ready);
int32_t explorer_open_with_entry_lookup_plan(ExplorerDirectoryKey path, bool resource_file,
                                             bool catalog_match);
bool explorer_open_with_prepare_launch(ExplorerOpenWith *state, bool has_desktop_file, bool has_service);
void explorer_open_with_launch_error(ExplorerOpenWith *state, ExplorerDirectoryKey error);
bool explorer_open_with_order(const ExplorerOpenWithChoice *choices, size_t len,
                              ExplorerDirectoryKey default_id, ExplorerOpenWithRanked *output);
/* Resolve association IDs to catalog indices, skipping missing IDs and preserving duplicates/order. */
bool explorer_open_with_discover(const ExplorerDirectoryKey *associations, size_t association_len,
                                 const ExplorerOpenWithCatalogChoice *catalog, size_t catalog_len,
                                 size_t *output, size_t *output_len);
#ifdef __cplusplus
}
#endif
#endif
