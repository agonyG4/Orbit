#ifndef ASTREA_EXPLORER_BACKEND_PROTOCOL_CORE_H
#define ASTREA_EXPLORER_BACKEND_PROTOCOL_CORE_H
#include "explorer_core.h"
#ifdef __cplusplus
extern "C" {
#endif

/* Call from the owning Qt thread. Returned frames, buffers and argument lists
 * own their contents; views borrow them until free. Worker chunks and stdin
 * payloads are raw bytes. A zero line limit disables the size check. */
typedef struct ExplorerBackendWorker ExplorerBackendWorker;
typedef struct ExplorerBackendFrame ExplorerBackendFrame;
typedef struct ExplorerBackendBuffer ExplorerBackendBuffer;
typedef struct ExplorerBackendArguments ExplorerBackendArguments;
enum ExplorerBackendFrameKind {
    EXPLORER_BACKEND_STREAM = 1,
    EXPLORER_BACKEND_COMPLETED,
    EXPLORER_BACKEND_FAILED,
    EXPLORER_BACKEND_LIMIT,
    EXPLORER_BACKEND_PROTOCOL_ERROR,
};
typedef struct ExplorerBackendFrameView {
    uint64_t id;
    uint8_t kind;
    ExplorerCoreString payload;
    ExplorerCoreString code;
    ExplorerCoreString error;
} ExplorerBackendFrameView;
enum ExplorerBackendCommand {
    EXPLORER_BACKEND_LIST = 1,
    EXPLORER_BACKEND_SEARCH,
    EXPLORER_BACKEND_DEVICES,
    EXPLORER_BACKEND_MOUNT,
    EXPLORER_BACKEND_UNMOUNT,
    EXPLORER_BACKEND_REMOUNT,
    EXPLORER_BACKEND_ARCHIVE,
    EXPLORER_BACKEND_METRICS,
    EXPLORER_BACKEND_UTILITY,
    EXPLORER_BACKEND_FILE_OP,
};
enum ExplorerBackendListFlag {
    EXPLORER_BACKEND_SHOW_HIDDEN = 1,
    EXPLORER_BACKEND_SORT_ASCENDING = 2,
    EXPLORER_BACKEND_FOLDERS_FIRST = 4,
    EXPLORER_BACKEND_PREVIEWS = 8,
};
ExplorerBackendWorker *explorer_backend_worker_new(void);
void explorer_backend_worker_free(ExplorerBackendWorker *state);
void explorer_backend_worker_track(ExplorerBackendWorker *state, uint64_t id, ExplorerCoreString operation);
void explorer_backend_worker_forget(ExplorerBackendWorker *state, uint64_t id);
void explorer_backend_worker_reset(ExplorerBackendWorker *state);
void explorer_backend_worker_push(ExplorerBackendWorker *state, ExplorerCoreString chunk);
ExplorerBackendFrame *explorer_backend_worker_next(ExplorerBackendWorker *state, size_t limit);
ExplorerBackendFrameView explorer_backend_frame_view(const ExplorerBackendFrame *frame);
void explorer_backend_frame_free(ExplorerBackendFrame *frame);
ExplorerBackendBuffer *explorer_backend_worker_request(uint64_t id, ExplorerCoreStringList arguments,
                                                       ExplorerCoreString payload, bool cancel);
ExplorerCoreString explorer_backend_buffer_view(const ExplorerBackendBuffer *buffer);
void explorer_backend_buffer_free(ExplorerBackendBuffer *buffer);
ExplorerBackendArguments *explorer_backend_command(uint8_t kind, ExplorerCoreStringList fields,
                                                    ExplorerCoreStringList items, uint8_t flags);
size_t explorer_backend_arguments_count(const ExplorerBackendArguments *args);
ExplorerCoreString explorer_backend_argument(const ExplorerBackendArguments *args, size_t index);
void explorer_backend_arguments_free(ExplorerBackendArguments *args);

typedef struct ExplorerBackendMetrics ExplorerBackendMetrics;
typedef struct ExplorerBackendMetricsCounts {
    int64_t bytes;
    int64_t file_count;
    int64_t directory_count;
    int64_t unreadable_count;
    int64_t scanned_entry_count;
} ExplorerBackendMetricsCounts;
typedef struct ExplorerBackendMetricsView {
    ExplorerCoreString operation;
    ExplorerCoreString state;
    ExplorerBackendMetricsCounts counts;
    ExplorerCoreString error_code;
    ExplorerCoreString error_message;
    size_t progress_count;
    ExplorerCoreString error;
} ExplorerBackendMetricsView;
ExplorerBackendMetrics *explorer_backend_metrics_decode(ExplorerCoreString payload, bool streaming);
ExplorerBackendMetricsView explorer_backend_metrics_view(const ExplorerBackendMetrics *decoded);
ExplorerBackendMetricsCounts explorer_backend_metrics_progress(const ExplorerBackendMetrics *decoded, size_t index);
void explorer_backend_metrics_free(ExplorerBackendMetrics *decoded);

#ifdef __cplusplus
}
#endif
#endif
