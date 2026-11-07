#ifndef ASTREA_EXPLORER_BACKEND_ROWS_CORE_H
#define ASTREA_EXPLORER_BACKEND_ROWS_CORE_H
#include "explorer_core.h"
#ifdef __cplusplus
extern "C" {
#endif

/* Decoded rows own their data. Returned strings borrow it until free. */
typedef struct ExplorerBackendRows ExplorerBackendRows;
enum ExplorerBackendRowKind {
    EXPLORER_BACKEND_LISTING_ROWS = 1,
    EXPLORER_BACKEND_DEVICE_ROWS,
    EXPLORER_BACKEND_DEVICE_OPERATION,
};
ExplorerBackendRows *explorer_backend_rows_decode(ExplorerCoreString input, uint8_t kind);
void explorer_backend_rows_free(ExplorerBackendRows *rows);
size_t explorer_backend_rows_count(const ExplorerBackendRows *rows);
ExplorerCoreString explorer_backend_rows_error(const ExplorerBackendRows *rows);
ExplorerCoreString explorer_backend_listing_name(const ExplorerBackendRows *rows, size_t index,
                                                  bool emblem, size_t item);

typedef struct ExplorerBackendListingRow {
    ExplorerCoreString file_name;
    ExplorerCoreString file_path;
    ExplorerCoreString file_url;
    bool file_is_dir;
    bool file_executable;
    bool file_hidden;
    int64_t file_size;
    int64_t file_modified;
    ExplorerCoreString file_kind;
    ExplorerCoreString file_preview_url;
    bool file_remote;
    bool file_metadata_limited;
    ExplorerCoreString file_filesystem;
    ExplorerCoreString file_preview_tier;
    size_t file_icon_names;
    ExplorerCoreString file_icon_file_url;
    ExplorerCoreString file_icon_file_version;
    size_t file_emblem_names;
    bool file_icon_metadata_ready;
    bool file_is_symlink;
    bool file_symlink_broken;
    ExplorerCoreString trash_item_id;
    ExplorerCoreString trash_info_path;
    ExplorerCoreString trash_location_id;
    ExplorerCoreString trash_original_path;
    ExplorerCoreString trash_deletion_date;
    ExplorerCoreString trash_mount_topdir;
    bool trash_available;
    ExplorerCoreString trash_orphan_state;
} ExplorerBackendListingRow;
ExplorerBackendListingRow explorer_backend__listing_row(const ExplorerBackendRows *rows, size_t index);

typedef struct ExplorerBackendDeviceRow {
    ExplorerCoreString id;
    ExplorerCoreString device_path;
    ExplorerCoreString title;
    ExplorerCoreString subtitle;
    ExplorerCoreString mount_path;
    ExplorerCoreString desired_mount_path;
    bool mounted;
    bool can_mount;
    bool can_unmount;
    bool can_remount;
    bool removable;
    ExplorerCoreString icon;
} ExplorerBackendDeviceRow;
ExplorerBackendDeviceRow explorer_backend__device_row(const ExplorerBackendRows *rows, size_t index);

typedef struct ExplorerBackendDeviceOperationRow {
    bool ok;
    ExplorerCoreString mount_path;
    ExplorerCoreString message;
} ExplorerBackendDeviceOperationRow;
ExplorerBackendDeviceOperationRow explorer_backend__device_operation_row(const ExplorerBackendRows *rows, size_t index);

#ifdef __cplusplus
}
#endif
#endif
