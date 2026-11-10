#ifndef ASTREA_EXPLORER_FAVORITE_DRAG_CORE_H
#define ASTREA_EXPLORER_FAVORITE_DRAG_CORE_H
#include "directory_index_core.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct ExplorerFavoriteDrag ExplorerFavoriteDrag;
typedef bool (*ExplorerFavoritePathAt)(void *context, intptr_t row, ExplorerDirectoryKey *out_path);
ExplorerFavoriteDrag *explorer_favorite_drag_new(void);
void explorer_favorite_drag_free(ExplorerFavoriteDrag *state);
bool explorer_favorite_drag_active(const ExplorerFavoriteDrag *state);
intptr_t explorer_favorite_index_of_path(ExplorerDirectoryKey path, intptr_t count,
                                        ExplorerFavoritePathAt path_at, void *context);
bool explorer_favorite_drag_begin(ExplorerFavoriteDrag *state, ExplorerDirectoryKey path, intptr_t row);
intptr_t explorer_favorite_drag_target(const ExplorerFavoriteDrag *state, ExplorerDirectoryKey path,
                                       intptr_t from, intptr_t target, intptr_t count);
bool explorer_favorite_drag_end(ExplorerFavoriteDrag *state);
#ifdef __cplusplus
}
#endif
#endif
