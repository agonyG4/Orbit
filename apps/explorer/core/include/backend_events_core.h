#ifndef ASTREA_EXPLORER_BACKEND_EVENTS_CORE_H
#define ASTREA_EXPLORER_BACKEND_EVENTS_CORE_H
#include "explorer_core.h"
#ifdef __cplusplus
extern "C" {
#endif

/* The decoded snapshot owns all data. Returned strings borrow until free. */
typedef struct ExplorerBackendEvents ExplorerBackendEvents;
typedef struct ExplorerBackendEventsView {
    size_t progress_count;
    size_t item_count;
    size_t capability_count;
    ExplorerCoreString error;
} ExplorerBackendEventsView;
ExplorerBackendEvents *explorer_backend_events_decode(ExplorerCoreString input, bool archive, bool streaming);
void explorer_backend_events_free(ExplorerBackendEvents *events);
ExplorerBackendEventsView explorer_backend_events_view(const ExplorerBackendEvents *events);
ExplorerCoreString explorer_backend_events_profile(const ExplorerBackendEvents *events, size_t index, size_t item);

typedef struct ExplorerBackendFileProgress {
    ExplorerCoreString mode;
    int32_t done_count;
    int32_t total_count;
    int32_t percent;
    ExplorerCoreString path;
    ExplorerCoreString file_name;
    int64_t done_bytes;
    int64_t total_bytes;
} ExplorerBackendFileProgress;
ExplorerBackendFileProgress explorer_backend_events__file_progress(const ExplorerBackendEvents *events, size_t index);

typedef struct ExplorerBackendArchiveProgress {
    ExplorerCoreString operation;
    ExplorerCoreString phase;
    int32_t done_count;
    int32_t total_count;
    int64_t bytes_done;
    int64_t bytes_total;
    double progress;
    int32_t percent;
    ExplorerCoreString current_path;
    ExplorerCoreString current_name;
    ExplorerCoreString status_text;
} ExplorerBackendArchiveProgress;
ExplorerBackendArchiveProgress explorer_backend_events__archive_progress(const ExplorerBackendEvents *events, size_t index);

typedef struct ExplorerBackendFileResult {
    bool ok;
    ExplorerCoreString mode;
    ExplorerCoreString destination;
    int32_t done_count;
    int32_t total_count;
    int32_t percent;
    ExplorerCoreString state;
    ExplorerCoreString error_code;
    ExplorerCoreString error_message;
} ExplorerBackendFileResult;
ExplorerBackendFileResult explorer_backend_events__file_result(const ExplorerBackendEvents *events);

typedef struct ExplorerBackendArchiveResult {
    ExplorerCoreString operation;
    ExplorerCoreString state;
    ExplorerCoreString error_code;
    ExplorerCoreString error_message;
    ExplorerCoreString destination;
    ExplorerCoreString phase;
    int32_t done_count;
    int32_t total_count;
    int64_t bytes_done;
    int64_t bytes_total;
    double progress;
    int32_t percent;
} ExplorerBackendArchiveResult;
ExplorerBackendArchiveResult explorer_backend_events__archive_result(const ExplorerBackendEvents *events);

typedef struct ExplorerBackendFileItem {
    ExplorerCoreString source;
    ExplorerCoreString target;
    ExplorerCoreString status;
    ExplorerCoreString error_code;
    ExplorerCoreString error_message;
} ExplorerBackendFileItem;
ExplorerBackendFileItem explorer_backend_events__file_item(const ExplorerBackendEvents *events, size_t index);

typedef struct ExplorerBackendCapability {
    ExplorerCoreString id;
    ExplorerCoreString label;
    ExplorerCoreString extension;
    bool create_supported;
    bool extract_supported;
    ExplorerCoreString create_provider;
    ExplorerCoreString extract_provider;
    bool create_password_supported;
    bool extract_password_supported;
    size_t profiles;
} ExplorerBackendCapability;
ExplorerBackendCapability explorer_backend_events__capability(const ExplorerBackendEvents *events, size_t index);

#ifdef __cplusplus
}
#endif
#endif
