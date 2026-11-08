#ifndef ASTREA_EXPLORER_NAVIGATION_REQUESTS_CORE_H
#define ASTREA_EXPLORER_NAVIGATION_REQUESTS_CORE_H
#include "directory_index_core.h"
#ifdef __cplusplus
extern "C" {
#endif

/* Calls are serialized on the Qt thread. Returned request and batch snapshots
 * own their paths; borrowed views remain valid until the snapshot is freed. */
typedef struct ExplorerNavRequests ExplorerNavRequests;
typedef struct ExplorerNavContent ExplorerNavContent;
typedef struct ExplorerNavMetadata ExplorerNavMetadata;
enum ExplorerNavRequestKind {
    EXPLORER_NAV_REQUEST_FAILURE = 0,
    EXPLORER_NAV_REQUEST_LIST = 1,
    EXPLORER_NAV_REQUEST_SEARCH = 2,
    EXPLORER_NAV_REQUEST_RECENT = 3,
};
typedef struct ExplorerNavContentView {
    uint64_t id;
    uint64_t generation;
    ExplorerDirectoryKey path;
    uint8_t kind;
} ExplorerNavContentView;

ExplorerNavRequests *explorer_nav_requests_new(void);
void explorer_nav_requests_free(ExplorerNavRequests *state);
uint64_t explorer_nav_requests_generation(const ExplorerNavRequests *state);
uint64_t explorer_nav_requests_begin(ExplorerNavRequests *state);
bool explorer_nav_requests_bind(ExplorerNavRequests *state, uint64_t id, uint64_t generation,
                                uint8_t kind, ExplorerDirectoryKey path);
ExplorerNavContent *explorer_nav_requests_cancel(ExplorerNavRequests *state);
ExplorerNavContent *explorer_nav_requests_complete(ExplorerNavRequests *state, uint64_t id,
                                                    uint8_t kind, ExplorerDirectoryKey path,
                                                    bool searching);
ExplorerNavContentView explorer_nav_content_view(const ExplorerNavContent *content);
void explorer_nav_content_free(ExplorerNavContent *content);

void explorer_nav_metadata_clear_queue(ExplorerNavRequests *state);
typedef struct ExplorerNavMetadataRange {
    int32_t first;
    int32_t end;
} ExplorerNavMetadataRange;
ExplorerNavMetadataRange explorer_nav_metadata_range(bool has_path, bool remote, int32_t rows,
                                                      int32_t first, int32_t last);
bool explorer_nav_metadata_eligible(bool remote, bool limited, bool local_file, bool ready);
void explorer_nav_metadata_offer(ExplorerNavRequests *state, ExplorerDirectoryKey path, size_t bytes);
/* -2 leaves the timer alone, -1 stops it, otherwise restart at the returned delay. */
int32_t explorer_nav_metadata_delay(const ExplorerNavRequests *state, bool initial_ready);
bool explorer_nav_metadata_resume(const ExplorerNavRequests *state, uint64_t completed_generation);
ExplorerNavMetadata *explorer_nav_metadata_reserve(ExplorerNavRequests *state, bool remote);
uint64_t explorer_nav_metadata_token(const ExplorerNavMetadata *batch);
size_t explorer_nav_metadata_count(const ExplorerNavMetadata *batch);
ExplorerDirectoryKey explorer_nav_metadata_path(const ExplorerNavMetadata *batch, size_t index);
void explorer_nav_metadata_free(ExplorerNavMetadata *batch);
bool explorer_nav_metadata_bind(ExplorerNavRequests *state, uint64_t token, uint64_t id);
typedef struct ExplorerNavMetadataCompletion {
    /* Zero means the response did not belong to this coordinator. */
    uint64_t generation;
    bool apply;
} ExplorerNavMetadataCompletion;
ExplorerNavMetadataCompletion explorer_nav_metadata_complete(ExplorerNavRequests *state,
    uint64_t id, bool ok, ExplorerDirectoryKey operation);
uint64_t explorer_nav_metadata_cancel(ExplorerNavRequests *state);

#ifdef __cplusplus
}
#endif
#endif
