#ifndef ASTREA_EXPLORER_PORTAL_CORE_H
#define ASTREA_EXPLORER_PORTAL_CORE_H
#include "explorer_core.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef struct PortalStartupOptions PortalStartupOptions;
typedef struct ExplorerPortalStartupView {
    ExplorerCoreString mode;
    ExplorerCoreString start_folder;
    bool has_start_folder;
    bool multiple;
    bool directory_only;
} ExplorerPortalStartupView;
PortalStartupOptions *explorer_portal_startup_parse(ExplorerCoreString json);
void explorer_portal_startup_free(PortalStartupOptions *options);
/* String views borrow the options until freed. */
ExplorerPortalStartupView explorer_portal_startup_view(const PortalStartupOptions *options);
bool explorer_portal_write_result(ExplorerCoreString primary, ExplorerCoreString fallback,
                                  ExplorerCoreString json);

typedef struct ExplorerPortal ExplorerPortal;
typedef struct ExplorerPortalDecision {
    ExplorerCoreString reason;
    size_t accepted_count;
} ExplorerPortalDecision;
typedef struct ExplorerPortalUtf16String {
    const uint16_t *data;
    size_t len;
} ExplorerPortalUtf16String;
/* The callback's UTF-16 view must remain readable until it returns and must
 * not reenter the portal. */
typedef bool (*ExplorerPortalSelectionItem)(void *context, size_t index,
                                             const uint16_t **data, size_t *len);
enum ExplorerPortalCancel {
    EXPLORER_PORTAL_REJECT = 1,
    EXPLORER_PORTAL_CLOSE,
    EXPLORER_PORTAL_CONSUMER_DIED,
    EXPLORER_PORTAL_TIMEOUT,
};
typedef bool (*ExplorerPortalDirectoryProbe)(void *context, size_t index);

/* A zero-length reason means no result. Other reason strings are static.
 * Calls are serialized on the Qt thread; the probe is used for Qt resources
 * only and must not reenter the core. */
ExplorerPortal *explorer_portal_new(void);
void explorer_portal_free(ExplorerPortal *portal);
void explorer_portal_begin(ExplorerPortal *portal, bool multiple, bool directory_only);
bool explorer_portal_active(const ExplorerPortal *portal);
/* Selection comparisons preserve UTF-16 code units, duplicates, and order.
 * Selected path views borrow the portal until its next mutation. */
bool explorer_portal_set_selection(ExplorerPortal *portal, size_t count,
                                  ExplorerPortalSelectionItem item, void *context);
size_t explorer_portal_selected_count(const ExplorerPortal *portal);
ExplorerPortalUtf16String explorer_portal_selected_path(const ExplorerPortal *portal, size_t index);
ExplorerPortalDecision explorer_portal_accept(ExplorerPortal *portal,
                                               ExplorerPortalDirectoryProbe probe, void *context);
ExplorerPortalDecision explorer_portal_cancel(ExplorerPortal *portal, uint8_t action);
#ifdef __cplusplus
}
#endif
#endif
