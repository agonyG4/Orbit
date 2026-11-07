#ifndef ASTREA_EXPLORER_NAVIGATION_LOCATION_CORE_H
#define ASTREA_EXPLORER_NAVIGATION_LOCATION_CORE_H
#include "directory_index_core.h"
#ifdef __cplusplus
extern "C" {
#endif

/* All strings borrow UTF-16 for the call. The folded path and URL scheme
 * observation come from Qt; path matching and watcher eligibility live here. */
bool explorer_location_remote(ExplorerDirectoryKey path, ExplorerDirectoryKey folded,
                              bool foreign_scheme, ExplorerDirectoryKey network_root,
                              ExplorerDirectoryKey prefixes);
bool explorer_location_should_watch(ExplorerDirectoryKey path, bool remote, bool searching);
#ifdef __cplusplus
}
#endif
#endif
