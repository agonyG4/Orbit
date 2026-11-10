#ifndef ASTREA_EXPLORER_I18N_CORE_H
#define ASTREA_EXPLORER_I18N_CORE_H
#include "backend_protocol_core.h"
#include "backend_utility_core.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Free the language buffer and decoded catalog with their respective free functions. */
ExplorerBackendBuffer *explorer_i18n_language(ExplorerCoreString settings, ExplorerCoreStringList candidates);
ExplorerBackendUtility *explorer_i18n_catalogs(ExplorerCoreString language, ExplorerCoreString primary,
                                             ExplorerCoreString fallback);
ExplorerBackendUtility *explorer_i18n_load(ExplorerCoreString settings_path,
                                           ExplorerCoreString catalog_directory,
                                           ExplorerCoreStringList candidates);
#ifdef __cplusplus
}
#endif
#endif
