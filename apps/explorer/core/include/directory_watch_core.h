#ifndef ASTREA_EXPLORER_DIRECTORY_WATCH_CORE_H
#define ASTREA_EXPLORER_DIRECTORY_WATCH_CORE_H
#include "directory_index_core.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef struct DirectoryWatch DirectoryWatch;
DirectoryWatch *explorer_directory_watch_new(void);
void explorer_directory_watch_free(DirectoryWatch *state);
/* Path borrows the state until mutation or free. */
ExplorerDirectoryKey explorer_directory_watch_path(const DirectoryWatch *state);
bool explorer_directory_watch_set(DirectoryWatch *state, ExplorerDirectoryKey path);
bool explorer_directory_watch_clear(DirectoryWatch *state);
bool explorer_directory_watch_state_unchanged(const DirectoryWatch *state,
                                               ExplorerDirectoryKey requested, bool registered);
int32_t explorer_directory_watch_state_delay(const DirectoryWatch *state, ExplorerDirectoryKey changed);

/* Inputs are readable native UTF-16 for the call. Registration is a Qt fact. */
bool explorer_directory_watch_unchanged(ExplorerDirectoryKey watched,
                                        ExplorerDirectoryKey requested, bool registered);
/* Positive means restart the debounce timer; zero means ignore the event. */
int32_t explorer_directory_watch_delay(ExplorerDirectoryKey watched, ExplorerDirectoryKey changed);

#ifdef __cplusplus
}
#endif
#endif
