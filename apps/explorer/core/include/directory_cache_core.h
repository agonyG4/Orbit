#ifndef ASTREA_EXPLORER_DIRECTORY_CACHE_CORE_H
#define ASTREA_EXPLORER_DIRECTORY_CACHE_CORE_H
#include "directory_index_core.h"
#ifdef __cplusplus
extern "C" {
#endif

/* Serialize calls and frees on the UI thread. Keys own exact UTF-16 copies.
 * A null key represents an ineligible listing. Zero means no slot.
 * Apply eviction bits (bit 0 is slot 1) before publishing the admitted rows;
 * a slot evicted by a mutation can be reused by that same mutation. */
typedef struct ExplorerListingCache ExplorerListingCache;
typedef struct ExplorerListingKey ExplorerListingKey;
typedef struct ExplorerListingChange
{
    uint8_t slot;
    uint8_t evicted;
} ExplorerListingChange;

ExplorerListingCache *explorer_listing_cache_new(void);
void explorer_listing_cache_free(ExplorerListingCache *cache);
ExplorerListingKey *explorer_listing_key_new(ExplorerDirectoryKey path,
                                            ExplorerDirectoryKey sort_field,
                                            bool absolute, bool remote, bool show_hidden,
                                            bool ascending, bool folders_first, bool previews);
void explorer_listing_key_free(ExplorerListingKey *key);
void explorer_listing_set_displayed(ExplorerListingCache *cache, const ExplorerListingKey *key);
bool explorer_listing_is_displayed(const ExplorerListingCache *cache, const ExplorerListingKey *key);
uint8_t explorer_listing_peek(const ExplorerListingCache *cache, const ExplorerListingKey *key);
void explorer_listing_touch(ExplorerListingCache *cache, const ExplorerListingKey *key);
uint8_t explorer_listing_discard(ExplorerListingCache *cache, const ExplorerListingKey *key);
ExplorerListingChange explorer_listing_remember(ExplorerListingCache *cache, size_t rows);

#ifdef __cplusplus
}
#endif
#endif
