#ifndef ASTREA_EXPLORER_PORTAL_CORE_H
#define ASTREA_EXPLORER_PORTAL_CORE_H
#include "explorer_core.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef struct ExplorerPortal ExplorerPortal;
typedef struct ExplorerPortalDecision {
    ExplorerCoreString reason;
    size_t accepted_count;
} ExplorerPortalDecision;
enum ExplorerPortalCancel {
    EXPLORER_PORTAL_REJECT = 1,
    EXPLORER_PORTAL_CLOSE,
    EXPLORER_PORTAL_CONSUMER_DIED,
    EXPLORER_PORTAL_TIMEOUT,
};
typedef bool (*ExplorerPortalDirectoryProbe)(void *context, size_t index);

/* A zero-length reason means no result. Other reason strings are static.
 * Calls are serialized on the Qt thread; a probe must not reenter the core. */
ExplorerPortal *explorer_portal_new(void);
void explorer_portal_free(ExplorerPortal *portal);
void explorer_portal_begin(ExplorerPortal *portal, bool multiple, bool directory_only);
bool explorer_portal_active(const ExplorerPortal *portal);
ExplorerPortalDecision explorer_portal_accept(ExplorerPortal *portal, size_t count,
                                               ExplorerPortalDirectoryProbe probe, void *context);
ExplorerPortalDecision explorer_portal_cancel(ExplorerPortal *portal, uint8_t action);
#ifdef __cplusplus
}
#endif
#endif
