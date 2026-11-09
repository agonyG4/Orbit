#ifndef ASTREA_EXPLORER_REQUEST_TRACKER_CORE_H
#define ASTREA_EXPLORER_REQUEST_TRACKER_CORE_H
#include "explorer_core.h"
#ifdef __cplusplus
extern "C" {
#endif

/* Serialize access on the owning Qt thread. Zero is never a live request ID. */
typedef struct ExplorerRequestTracker ExplorerRequestTracker;
typedef struct ExplorerRequestInfo {
    uint8_t kind;
    int32_t progress;
    bool found;
} ExplorerRequestInfo;
typedef struct ExplorerRequestReservation {
    uint64_t epoch;
    uint64_t superseded;
} ExplorerRequestReservation;
enum ExplorerRequestAction {
    EXPLORER_REQUEST_PEEK,
    EXPLORER_REQUEST_TAKE,
    EXPLORER_REQUEST_PROGRESS,
};
ExplorerRequestTracker *explorer_tracker_new(void);
void explorer_tracker_free(ExplorerRequestTracker *state);
void explorer_tracker_insert(ExplorerRequestTracker *state, uint64_t id, uint8_t kind);
ExplorerRequestInfo explorer_tracker_request(ExplorerRequestTracker *state, uint64_t id, uint8_t action);
enum ExplorerRequestStreamRoute {
    EXPLORER_STREAM_IGNORE,
    EXPLORER_STREAM_FILE,
    EXPLORER_STREAM_ARCHIVE,
    EXPLORER_STREAM_METRICS,
};
uint8_t explorer_tracker_stream_route(uint8_t kind);
bool explorer_tracker_salvage_stdout(uint8_t kind, bool stdout_nonempty);
size_t explorer_tracker_replay_start(int32_t seen, size_t decoded);
ExplorerRequestReservation explorer_tracker_reserve(ExplorerRequestTracker *state, bool replace);
bool explorer_tracker_reserved(const ExplorerRequestTracker *state, uint64_t epoch);
bool explorer_tracker_bind(ExplorerRequestTracker *state, uint64_t epoch, uint64_t id);
uint64_t explorer_tracker_active(const ExplorerRequestTracker *state);
bool explorer_tracker_matches_active(const ExplorerRequestTracker *state, uint64_t id);
bool explorer_tracker_finish(ExplorerRequestTracker *state, uint64_t id);
uint64_t explorer_tracker_complete(ExplorerRequestTracker *state, uint64_t id);
uint64_t explorer_tracker_cancel_epoch(ExplorerRequestTracker *state, uint64_t epoch);
#ifdef __cplusplus
}
#endif
#endif
