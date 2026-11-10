#ifndef ASTREA_EXPLORER_I18N_CORE_H
#define ASTREA_EXPLORER_I18N_CORE_H
#include "backend_protocol_core.h"
#include "backend_utility_core.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Free the language buffer and decoded catalog with their respective free functions. */
typedef ExplorerCoreStringList (*ExplorerI18nCatalogNames)(ExplorerCoreString directory);
typedef bool (*ExplorerI18nCatalogNameMatches)(ExplorerCoreString name);
typedef int32_t (*ExplorerI18nCatalogNameCompare)(ExplorerCoreString left, ExplorerCoreString right);
ExplorerBackendBuffer *explorer_i18n_language(ExplorerCoreString settings, ExplorerCoreStringList candidates);
ExplorerBackendUtility *explorer_i18n_catalogs(ExplorerCoreString language, ExplorerCoreString primary,
                                             ExplorerCoreString fallback);
ExplorerBackendUtility *explorer_i18n_load(ExplorerCoreString settings_path,
                                           ExplorerCoreString catalog_directory,
                                           ExplorerI18nCatalogNames names_callback,
                                           ExplorerI18nCatalogNameMatches matches_callback,
                                           ExplorerI18nCatalogNameCompare compare_callback);
#ifdef __cplusplus
}
#endif
#endif
