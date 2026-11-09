#ifndef ASTREA_EXPLORER_DIRECTORY_WATCH_CORE_H
#define ASTREA_EXPLORER_DIRECTORY_WATCH_CORE_H
#include "directory_index_core.h"
#ifdef __cplusplus
extern "C" {
#endif

/* Inputs are readable native UTF-16 for the call. Registration is a Qt fact. */
bool explorer_directory_watch_unchanged(ExplorerDirectoryKey watched,
                                        ExplorerDirectoryKey requested, bool registered);
/* Positive means restart the debounce timer; zero means ignore the event. */
int32_t explorer_directory_watch_delay(ExplorerDirectoryKey watched, ExplorerDirectoryKey changed);

#ifdef __cplusplus
}
#endif
#endif
