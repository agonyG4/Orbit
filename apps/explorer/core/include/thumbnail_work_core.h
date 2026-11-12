#ifndef ASTREA_EXPLORER_THUMBNAIL_WORK_CORE_H
#define ASTREA_EXPLORER_THUMBNAIL_WORK_CORE_H
#include "directory_index_core.h"
#include "backend_protocol_core.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct ExplorerThumbnailLimits {
    int32_t visited;
    int32_t depth;
    size_t pending;
    size_t batch;
} ExplorerThumbnailLimits;
typedef struct ExplorerThumbnailCandidate {
    ExplorerDirectoryKey path;
    int64_t modified;
} ExplorerThumbnailCandidate;
typedef struct ExplorerThumbnailWindow {
    size_t count;
    size_t next;
} ExplorerThumbnailWindow;
typedef struct ExplorerThumbnailSchedule {
    size_t index;
    int32_t delay;
} ExplorerThumbnailSchedule;
/* UI-thread state. Paths are exact UTF-16; confirm borrows until the next call. */
typedef struct ThumbnailFolders ThumbnailFolders;
typedef struct ExplorerThumbnailFolderSchedule {
    ExplorerThumbnailSchedule plan;
    int32_t offset;
} ExplorerThumbnailFolderSchedule;
ThumbnailFolders *explorer_thumbnail_folders_new(void);
void explorer_thumbnail_folders_free(ThumbnailFolders *state);
/* Empty path clears observation. Return -1 to leave the timer, 0 to stop it,
 * or a positive dwell interval to restart it. */
int32_t explorer_thumbnail_folders_observe(ThumbnailFolders *state, ExplorerDirectoryKey path,
                                           int32_t dwell_ms);
ExplorerDirectoryKey explorer_thumbnail_folders_confirm(ThumbnailFolders *state);
ExplorerThumbnailFolderSchedule explorer_thumbnail_folders_schedule(
    ThumbnailFolders *state, const ExplorerDirectoryKey *roots, size_t count,
    int64_t now, int32_t rescan);
void explorer_thumbnail_folders_scanned(ThumbnailFolders *state, ExplorerDirectoryKey path,
                                       int64_t now, int32_t rescan, int32_t offset);
void explorer_thumbnail_folders_reset_scans(ThumbnailFolders *state);
ExplorerThumbnailLimits explorer_thumbnail_limits(void);
typedef struct ExplorerThumbnailScan ExplorerThumbnailScan;
/* Copies paths. Null means the root is excluded or an input is invalid. */
ExplorerThumbnailScan *explorer_thumbnail_scan_new(ExplorerDirectoryKey root, ExplorerDirectoryKey cache,
                                                   const ExplorerDirectoryKey *prepared, size_t count);
void explorer_thumbnail_scan_free(ExplorerThumbnailScan *scan);
/* Path borrows the active directory until the next call to next or free. */
ExplorerDirectoryKey explorer_thumbnail_scan_next(ExplorerThumbnailScan *scan);
bool explorer_thumbnail_scan_visit(ExplorerThumbnailScan *scan);
void explorer_thumbnail_scan_push(ExplorerThumbnailScan *scan, ExplorerDirectoryKey child);
bool explorer_thumbnail_scan_prepared(const ExplorerThumbnailScan *scan, ExplorerDirectoryKey path,
                                      uint8_t mode);
typedef struct ExplorerScannedFiles ExplorerScannedFiles;
ExplorerScannedFiles *explorer_thumbnail_scan_files(
    ExplorerCoreString root, ExplorerCoreString cache, ExplorerCoreStringList prepared, size_t offset,
    void *context, bool (*local)(void *, ExplorerCoreString), uint8_t (*mode)(void *, ExplorerCoreString),
    bool (*cancelled)(void *));
void explorer_thumbnail_scan_files_free(ExplorerScannedFiles *result);
size_t explorer_thumbnail_scan_files_count(const ExplorerScannedFiles *result, size_t *next);
ExplorerCoreString explorer_thumbnail_scan_files_item(const ExplorerScannedFiles *result, size_t index,
                                                      int64_t *modified);
bool explorer_thumbnail_supported(ExplorerCoreString value, bool filesystem);
/* Output must hold min(count, 512) indices. */
ExplorerThumbnailWindow explorer_thumbnail_window(const ExplorerThumbnailCandidate *candidates,
                                                   size_t count, size_t offset, size_t *output);
/* Callback supplies the encoded path length, or zero for an ineligible item.
 * Output holds at least explorer_thumbnail_limits().batch indices. */
typedef size_t (*ExplorerThumbnailBatchCandidate)(void *context, size_t index);
typedef struct ExplorerThumbnailBatch {
    size_t count;
    size_t consumed;
} ExplorerThumbnailBatch;
ExplorerThumbnailBatch explorer_thumbnail_batch(size_t count, ExplorerThumbnailBatchCandidate candidate,
                                                 void *context, size_t *output);
bool explorer_thumbnail_fixed_device(uint32_t major_number, uint32_t minor_number);
bool explorer_thumbnail_storage_eligible(bool valid, bool ready, ExplorerCoreString filesystem,
                                         ExplorerCoreString path);
/* Returns 0 or 1 for a decision, 2 when Qt must provide storage information. */
uint8_t explorer_thumbnail_storage_probe(ExplorerCoreString path);
int32_t explorer_thumbnail_folder_mode_parse(ExplorerCoreString mode);
typedef enum ExplorerThumbnailFolderFact {
    ExplorerThumbnailFolderAbsolute = 0,
    ExplorerThumbnailFolderDirectory = 1,
    ExplorerThumbnailFolderSymlink = 2,
    ExplorerThumbnailFolderStorage = 3
} ExplorerThumbnailFolderFact;
typedef bool (*ExplorerThumbnailFolderFactCallback)(void *context, int32_t fact);
bool explorer_thumbnail_folder_observation_eligible(bool eligible, ExplorerDirectoryKey path, void *context,
                                                    ExplorerThumbnailFolderFactCallback fact);
int32_t explorer_thumbnail_folder_mode_request(ExplorerCoreString mode, ExplorerDirectoryKey path, void *context,
                                               ExplorerThumbnailFolderFactCallback fact);
ExplorerBackendBuffer *explorer_thumbnail_folder_canonical(ExplorerDirectoryKey path);
ExplorerCoreString explorer_thumbnail_folder_mode_label(int32_t mode);
uint16_t explorer_thumbnail_tier(ExplorerCoreString tier);
bool explorer_thumbnail_tier_recognized(ExplorerCoreString tier);
bool explorer_thumbnail_sync_candidate(uint16_t tier, int64_t bytes);
bool explorer_thumbnail_sync_image(bool png, int32_t width, int32_t height);
bool explorer_thumbnail_needs_downscale(int32_t original_width, int32_t original_height,
                                        int32_t requested_width, int32_t requested_height);
int64_t explorer_thumbnail_decoded_cost(int64_t bytes);
typedef struct ExplorerThumbnailSource {
    int64_t bytes;
    bool remote;
    bool limited;
    bool directory;
    bool symlink;
    bool broken;
} ExplorerThumbnailSource;
typedef struct ExplorerThumbnailRefreshRow {
    ExplorerDirectoryKey path;
    ExplorerThumbnailSource source;
    int64_t modified;
    bool has_modified, has_preview;
} ExplorerThumbnailRefreshRow;
typedef struct ExplorerThumbnailCachePath {
    ExplorerDirectoryKey path;
    bool local;
    bool resource_file;
} ExplorerThumbnailCachePath;
/* Outputs are one-based indices into previous, or zero to keep the current row.
 * Callbacks provide Qt URL facts synchronously for matched candidates only. */
void explorer_thumbnail_refresh_plan(const ExplorerThumbnailRefreshRow *previous,
                                      size_t previous_count,
                                      const ExplorerThumbnailRefreshRow *current,
                                      size_t current_count, void *context,
                                      uint16_t (*tier)(void *, bool, size_t),
                                      ExplorerThumbnailCachePath (*cached)(void *, size_t), size_t *output);
bool explorer_thumbnail_preview_allowed(bool remote, bool directory, bool broken);
typedef struct ThumbnailPreparationWork ThumbnailPreparationWork;
ThumbnailPreparationWork *explorer_thumbnail_work_new(void);
void explorer_thumbnail_work_free(ThumbnailPreparationWork *state);
bool explorer_thumbnail_work_set_enabled(ThumbnailPreparationWork *state, bool enabled);
bool explorer_thumbnail_work_set_foreground_busy(ThumbnailPreparationWork *state, bool busy);
int32_t explorer_thumbnail_work_delay(const ThumbnailPreparationWork *state, int32_t requested_ms);
bool explorer_thumbnail_work_ready(const ThumbnailPreparationWork *state, bool foreground_pending,
                                   int64_t idle_elapsed_ms, int64_t idle_required_ms);
bool explorer_thumbnail_work_begin_scan(ThumbnailPreparationWork *state);
bool explorer_thumbnail_work_finish_scan(ThumbnailPreparationWork *state);
bool explorer_thumbnail_work_start_request(ThumbnailPreparationWork *state);
void explorer_thumbnail_work_bind_request(ThumbnailPreparationWork *state, uint64_t request);
bool explorer_thumbnail_work_finish_request(ThumbnailPreparationWork *state, uint64_t request);
bool explorer_thumbnail_work_accept_scan(const ThumbnailPreparationWork *state, bool cancelled);
void explorer_thumbnail_work_clear_candidates(ThumbnailPreparationWork *state);
bool explorer_thumbnail_work_push_candidate(ThumbnailPreparationWork *state, ExplorerDirectoryKey path);
size_t explorer_thumbnail_work_candidate_count(const ThumbnailPreparationWork *state);
uint64_t explorer_thumbnail_work_candidate_revision(const ThumbnailPreparationWork *state);
ExplorerDirectoryKey explorer_thumbnail_work_candidate_at(const ThumbnailPreparationWork *state, size_t index);
bool explorer_thumbnail_work_begin_batch(ThumbnailPreparationWork *state, uint64_t revision);
bool explorer_thumbnail_work_batch_step(ThumbnailPreparationWork *state, uint64_t revision, size_t bytes);
size_t explorer_thumbnail_work_batch_selected(const ThumbnailPreparationWork *state, uint64_t revision,
                                               size_t index);
bool explorer_thumbnail_work_finish_batch(ThumbnailPreparationWork *state, uint64_t revision,
                                          ExplorerThumbnailBatch *output);
enum ExplorerThumbnailScanAction {
    ExplorerThumbnailScanSkip = 0,
    ExplorerThumbnailScanQueueFile = 1,
    ExplorerThumbnailScanTraverseDirectory = 2,
};
uint8_t explorer_thumbnail_scan_entry(bool directory, bool file, bool readable, bool symlink,
                                      bool supported, bool prepared);
ExplorerBackendBuffer *explorer_thumbnail_decoded_key(ExplorerCoreString url, int64_t bytes,
                                                       int64_t modified, int32_t width, int32_t height);
int32_t explorer_thumbnail_cache_budget(int32_t kib);
bool explorer_thumbnail_cache_admit(int64_t cost, int64_t budget);
typedef struct ThumbnailDecodedCache ThumbnailDecodedCache;
typedef void (*ExplorerThumbnailCacheRemove)(void *context, ExplorerCoreString key);
ThumbnailDecodedCache *explorer_thumbnail_decoded_cache_new(void);
void explorer_thumbnail_decoded_cache_free(ThumbnailDecodedCache *cache);
void explorer_thumbnail_decoded_cache_set_budget(ThumbnailDecodedCache *cache, int64_t budget,
                                                  void *context,
                                                  ExplorerThumbnailCacheRemove remove);
bool explorer_thumbnail_decoded_cache_touch(ThumbnailDecodedCache *cache, ExplorerCoreString key);
bool explorer_thumbnail_decoded_cache_insert(ThumbnailDecodedCache *cache, ExplorerCoreString key,
                                             int64_t cost, void *context,
                                             ExplorerThumbnailCacheRemove remove);
#ifdef __cplusplus
}
#endif
#endif
