#ifndef ASTREA_EXPLORER_BACKEND_PROTOCOL_CORE_H
#define ASTREA_EXPLORER_BACKEND_PROTOCOL_CORE_H
#include "explorer_core.h"
#include "directory_index_core.h"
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
typedef struct BackendProgram BackendProgram;
BackendProgram *explorer_backend_resolve_program(ExplorerDirectoryKey configured,
                                                ExplorerDirectoryKey application_dir, bool worker);
ExplorerDirectoryKey explorer_backend_program_view(const BackendProgram *program);
void explorer_backend_program_free(BackendProgram *program);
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

/* Request lifecycle policy shared by Qt process transports. Call from the
 * owning Qt thread; state is opaque and each operation is serialized. */
typedef struct ExplorerBackendLifecycle ExplorerBackendLifecycle;
typedef struct ExplorerBackendRequestIdAllocator ExplorerBackendRequestIdAllocator;
ExplorerBackendRequestIdAllocator *explorer_backend_request_id_allocator_new(void);
uint64_t explorer_backend_request_id_allocate(ExplorerBackendRequestIdAllocator *allocator);
void explorer_backend_request_id_allocator_free(ExplorerBackendRequestIdAllocator *allocator);
enum ExplorerBackendProcessOutcome {
    EXPLORER_BACKEND_PROCESS_SUCCESS = 0,
    EXPLORER_BACKEND_PROCESS_CRASHED = 1,
    EXPLORER_BACKEND_PROCESS_NONZERO_EXIT = 2,
};
enum ExplorerBackendTerminalCause {
    EXPLORER_BACKEND_TERMINAL_CAUSE_COMPLETED = 0,
    EXPLORER_BACKEND_TERMINAL_CAUSE_CANCELLED = 1,
    EXPLORER_BACKEND_TERMINAL_CAUSE_TIMED_OUT = 2,
    EXPLORER_BACKEND_TERMINAL_CAUSE_PROCESS_CRASHED = 3,
    EXPLORER_BACKEND_TERMINAL_CAUSE_OUTPUT_LIMIT = 4,
    EXPLORER_BACKEND_TERMINAL_CAUSE_PROCESS_EXIT = 5,
    EXPLORER_BACKEND_TERMINAL_CAUSE_PROCESS_ERROR = 6,
    EXPLORER_BACKEND_TERMINAL_CAUSE_LINE_LIMIT = 7,
    EXPLORER_BACKEND_TERMINAL_CAUSE_PROTOCOL_FAILURE = 8,
    EXPLORER_BACKEND_TERMINAL_CAUSE_WORKER_START_FAILURE = 9,
    EXPLORER_BACKEND_TERMINAL_CAUSE_WORKER_CRASHED = 10,
    EXPLORER_BACKEND_TERMINAL_CAUSE_SHUTDOWN = 11,
    EXPLORER_BACKEND_TERMINAL_CAUSE_INPUT_LIMIT = 12,
};
enum ExplorerBackendTerminalDecision {
    EXPLORER_BACKEND_TERMINAL_IGNORE = 0,
    EXPLORER_BACKEND_TERMINAL_PUBLISH = 1,
    EXPLORER_BACKEND_TERMINAL_PUBLISH_AND_CANCEL = 2,
};
ExplorerBackendLifecycle *explorer_backend_lifecycle_new(void);
void explorer_backend_lifecycle_free(ExplorerBackendLifecycle *state);
bool explorer_backend_lifecycle_begin(ExplorerBackendLifecycle *state, uint64_t id);
bool explorer_backend_lifecycle_queue(ExplorerBackendLifecycle *state, uint64_t id);
uint64_t explorer_backend_lifecycle_take_queued(ExplorerBackendLifecycle *state);
enum ExplorerBackendTerminalDecision explorer_backend_lifecycle_terminal(
    ExplorerBackendLifecycle *state, uint64_t id, enum ExplorerBackendTerminalCause cause);
typedef struct ExplorerBackendTerminalErrorView {
    ExplorerCoreString code;
    ExplorerCoreString message;
} ExplorerBackendTerminalErrorView;
ExplorerBackendTerminalErrorView explorer_backend_terminal_error(
    enum ExplorerBackendTerminalCause cause, bool persistent);
bool explorer_backend_lifecycle_is_cancelling(const ExplorerBackendLifecycle *state, uint64_t id);
bool explorer_backend_lifecycle_finish(ExplorerBackendLifecycle *state, uint64_t id);
enum ExplorerBackendProcessOutcome explorer_backend_process_outcome(bool normal_exit, int32_t exit_code);

typedef struct ExplorerBackendOutputCaptureDecision {
    uint64_t retained_bytes;
    bool exceeded_limit;
} ExplorerBackendOutputCaptureDecision;
/* A zero limit means unbounded capture. Input sizes are unsigned 64-bit byte counts. */
ExplorerBackendOutputCaptureDecision explorer_backend_output_capture_decision(
    uint64_t current_bytes, uint64_t incoming_bytes, uint64_t limit_bytes);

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
