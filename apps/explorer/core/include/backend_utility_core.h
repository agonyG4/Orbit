#ifndef ASTREA_EXPLORER_BACKEND_UTILITY_CORE_H
#define ASTREA_EXPLORER_BACKEND_UTILITY_CORE_H
#include "explorer_core.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef struct ExplorerBackendUtility ExplorerBackendUtility;
enum ExplorerBackendUtilityKind {
    EXPLORER_UTILITY_NULL,
    EXPLORER_UTILITY_BOOL,
    EXPLORER_UTILITY_INTEGER,
    EXPLORER_UTILITY_NUMBER,
    EXPLORER_UTILITY_STRING,
    EXPLORER_UTILITY_ARRAY,
    EXPLORER_UTILITY_OBJECT,
};
typedef struct ExplorerBackendUtilityNode {
    ExplorerCoreString key;
    ExplorerCoreString string;
    size_t end;
    int64_t integer;
    double number;
    uint8_t kind;
} ExplorerBackendUtilityNode;

/* String views borrow the decoded reply until free. Node zero is the root.
 * Children follow a container in order; end is the next node after a subtree. */
ExplorerBackendUtility *explorer_backend_utility_decode(ExplorerCoreString input);
ExplorerCoreString explorer_backend_utility_error(const ExplorerBackendUtility *decoded);
ExplorerBackendUtilityNode explorer_backend_utility_node(const ExplorerBackendUtility *decoded, size_t index);
void explorer_backend_utility_free(ExplorerBackendUtility *decoded);
#ifdef __cplusplus
}
#endif
#endif
