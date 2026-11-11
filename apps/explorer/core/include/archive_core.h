#ifndef ASTREA_EXPLORER_ARCHIVE_CORE_H
#define ASTREA_EXPLORER_ARCHIVE_CORE_H
#include "explorer_core.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Calls/destruction serialized on the owning Qt thread. Inputs are readable,
 * aligned borrowed UTF-8/array ranges for the call; outputs separate/writable.
 * All returned views belong to independently owned snapshots until free.
 * Invalid ABI input does not mutate state; PANIC is fatal. No Qt callbacks run
 * while Rust holds state. Filename and trimming projections use the explicit
 * UTF-16 archive helpers below; path normalization remains in Qt. */
typedef struct ExplorerArchive ExplorerArchive;
typedef struct ExplorerArchiveSnapshot ExplorerArchiveSnapshot;
typedef struct ExplorerArchiveQtString { const uint16_t *data; size_t len; } ExplorerArchiveQtString;
typedef struct ExplorerArchiveQtBuffer { uint16_t *data; size_t len; } ExplorerArchiveQtBuffer;
typedef struct ExplorerArchiveNumbers
{
    int32_t done, total;
    int64_t bytes_done, bytes_total;
    double progress;
    int32_t percent;
} ExplorerArchiveNumbers;
typedef struct ExplorerArchiveCapability
{
    ExplorerCoreString id, label, extension, extension_lower;
    bool create, extract;
    ExplorerCoreStringList profiles;
    ExplorerCoreString create_provider, extract_provider;
    bool create_password, extract_password;
} ExplorerArchiveCapability;
typedef struct ExplorerArchiveRequest
{
    ExplorerCoreString kind;
    ExplorerCoreStringList sources;
    ExplorerCoreString path, destination, format, profile, password, policy, mode;
} ExplorerArchiveRequest;
typedef struct ExplorerArchiveResult
{
    ExplorerCoreString operation, state, error_code, error_message, destination, phase;
    ExplorerArchiveNumbers numbers;
    const ExplorerArchiveCapability *capabilities;
    size_t capability_count;
} ExplorerArchiveResult;
typedef struct ExplorerArchiveProgress
{
    ExplorerCoreString operation, phase;
    ExplorerArchiveNumbers numbers;
    ExplorerCoreString path, name, status;
} ExplorerArchiveProgress;
enum ExplorerArchiveOperation
{
    EXPLORER_ARCHIVE_READ,
    EXPLORER_ARCHIVE_CAPABILITIES,
    EXPLORER_ARCHIVE_EXTRACT_DEFAULT,
    EXPLORER_ARCHIVE_EXTRACT_HERE,
    EXPLORER_ARCHIVE_EXTRACT_AUTO,
    EXPLORER_ARCHIVE_CREATE,
    EXPLORER_ARCHIVE_PASSWORD,
    EXPLORER_ARCHIVE_CONFLICT,
    EXPLORER_ARCHIVE_CANCEL_PASSWORD,
    EXPLORER_ARCHIVE_CANCEL_CONFLICT,
    EXPLORER_ARCHIVE_CANCEL_ACTIVE,
    EXPLORER_ARCHIVE_BOUND,
    EXPLORER_ARCHIVE_PROGRESS,
    EXPLORER_ARCHIVE_FINISHED,
    EXPLORER_ARCHIVE_FAILED
};
typedef struct ExplorerArchiveInput
{
    uint64_t id, epoch;
    ExplorerArchiveRequest request;
    /* CREATE: filename of first source, request.path is the trimmed name.
     * EXTRACT: native filename/case-folded filename/lowercase path; request.destination is
     * folder name for DEFAULT, destination path otherwise. current is native
     * navigation path for starts, cleaned navigation path for FINISHED.
     * FINISHED: parent is cleaned absolute parent of the published destination;
     * conflict_name is native filename of destination (or requested fallback).
     * PASSWORD/CONFLICT: text. FAILED: result.error_code/error_message. */
    ExplorerCoreString filename, lower_filename, lower_path, current, parent, conflict_name, text;
    ExplorerArchiveResult result;
    ExplorerArchiveProgress progress;
} ExplorerArchiveInput;
enum ExplorerArchiveText
{
    EXPLORER_ARCHIVE_FILENAME,
    EXPLORER_ARCHIVE_STATUS,
    EXPLORER_ARCHIVE_ERROR,
    EXPLORER_ARCHIVE_DESTINATION,
    EXPLORER_ARCHIVE_DESTINATION_RESULT,
    EXPLORER_ARCHIVE_PHASE,
    EXPLORER_ARCHIVE_CURRENT_PATH,
    EXPLORER_ARCHIVE_CURRENT_NAME,
    EXPLORER_ARCHIVE_OPERATION_KIND,
    EXPLORER_ARCHIVE_WORKFLOW_STATE,
    EXPLORER_ARCHIVE_PASSWORD_ERROR,
    EXPLORER_ARCHIVE_CONFLICT_DESTINATION,
    EXPLORER_ARCHIVE_CONFLICT_NAME,
    EXPLORER_ARCHIVE_CONFLICT_POLICY,
    EXPLORER_ARCHIVE_REMAINING,
    EXPLORER_ARCHIVE_REQUESTED_DESTINATION,
    EXPLORER_ARCHIVE_TEXT_COUNT
};
enum ExplorerArchiveEffect
{
    EXPLORER_ARCHIVE_PUBLISH,
    EXPLORER_ARCHIVE_CAPABILITIES_CHANGED,
    EXPLORER_ARCHIVE_START,
    EXPLORER_ARCHIVE_CANCEL,
    EXPLORER_ARCHIVE_SELECTED,
    EXPLORER_ARCHIVE_COMPLETE
};
typedef struct ExplorerArchiveView
{
    uint64_t request, epoch;
    int32_t revision;
    bool running, password_prompt, conflict, occupied, accepted;
    ExplorerArchiveNumbers numbers;
    ExplorerCoreString text[EXPLORER_ARCHIVE_TEXT_COUNT];
    const ExplorerArchiveCapability *capabilities;
    size_t capability_count;
    const int32_t *effects;
    size_t effect_count;
    ExplorerArchiveRequest start;
    uint64_t cancel_id, completed_id;
    ExplorerCoreString selected, completed_operation;
    bool completed_ok, waiting_cancel;
    ExplorerArchiveResult completed_result;
} ExplorerArchiveView;
ExplorerArchive *explorer_archive_new(void);
void explorer_archive_free(ExplorerArchive *state);
/* State commits before effects. Execute state-sensitive effects only while epoch
 * remains current; COMPLETE is a detached terminal event, delivered once even if
 * a reentrant callback starts another job. Bind START's returned backend ID using
 * the snapshot epoch (0 means refusal). Reservations block concurrent starts. */
int32_t explorer_archive_apply(ExplorerArchive *state, int32_t operation,
                               const ExplorerArchiveInput *input, ExplorerArchiveSnapshot **out);
ExplorerArchiveView explorer_archive_view(const ExplorerArchiveSnapshot *snapshot);
void explorer_archive_snapshot_free(ExplorerArchiveSnapshot *snapshot);
int32_t explorer_archive_can_extract(const ExplorerArchive *state, ExplorerCoreString lower_path,
                                     bool *out);
/* Native filename and its Qt case-folded projection; owned byte output uses core_bytes_free. */
int32_t explorer_archive_stem(ExplorerCoreString filename, ExplorerCoreString lower_filename,
                              ExplorerCoreBytes *out);
/* Qt-compatible filename and trimming projections for Unix paths. UTF-16 descriptors preserve NULs
 * and unpaired surrogates. Returned buffers are freed with the matching helper. */
int32_t explorer_archive_qt_file_name(ExplorerArchiveQtString path, ExplorerArchiveQtBuffer *out);
int32_t explorer_archive_qt_trimmed(ExplorerArchiveQtString value, ExplorerArchiveQtBuffer *out);
void explorer_archive_qt_buffer_free(ExplorerArchiveQtBuffer value);
#ifdef __cplusplus
}
#endif
#endif
