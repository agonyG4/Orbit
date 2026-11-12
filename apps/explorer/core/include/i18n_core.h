#ifndef ASTREA_EXPLORER_I18N_CORE_H
#define ASTREA_EXPLORER_I18N_CORE_H
#include "backend_protocol_core.h"
#include "backend_utility_core.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Free the language buffer and decoded catalog with their respective free functions. */
typedef struct ExplorerI18nRawName { const uint8_t *data; size_t len; } ExplorerI18nRawName;
typedef void (*ExplorerI18nCatalogSort)(ExplorerI18nRawName *names, size_t count);
typedef int32_t (*ExplorerI18nCatalogCompare)(ExplorerI18nRawName left, ExplorerI18nRawName right);
typedef bool (*ExplorerI18nCatalogNameMatches)(ExplorerI18nRawName name);
typedef size_t (*ExplorerI18nCatalogNameDecode)(ExplorerI18nRawName name, uint8_t *output, size_t capacity);
ExplorerBackendBuffer *explorer_i18n_language(ExplorerCoreString settings, ExplorerCoreStringList candidates);
ExplorerBackendUtility *explorer_i18n_catalogs(ExplorerCoreString language, ExplorerCoreString primary,
                                             ExplorerCoreString fallback);
ExplorerBackendUtility *explorer_i18n_load(ExplorerCoreString settings_path,
                                           ExplorerCoreString catalog_directory,
                                           ExplorerI18nCatalogSort sort_callback,
                                           ExplorerI18nCatalogCompare compare_callback,
                                           ExplorerI18nCatalogNameMatches matches_callback,
                                           ExplorerI18nCatalogNameDecode decode_callback);
#ifdef __cplusplus
}
#endif
#endif
