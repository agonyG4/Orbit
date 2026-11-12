#ifndef ASTREA_EXPLORER_NAVIGATION_PRESENTATION_CORE_H
#define ASTREA_EXPLORER_NAVIGATION_PRESENTATION_CORE_H
#include "directory_index_core.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef struct ExplorerNavigationPresentation ExplorerNavigationPresentation;
typedef struct ExplorerNavigationPresentationView {
    ExplorerDirectoryKey query;
    ExplorerDirectoryKey root;
    bool active;
    bool visible;
    bool ready;
} ExplorerNavigationPresentationView;
enum ExplorerNavigationSearchOperation {
    EXPLORER_SEARCH_QUERY = 1,
    EXPLORER_SEARCH_OPEN,
    EXPLORER_SEARCH_BEGIN,
    EXPLORER_SEARCH_CLEAR,
    EXPLORER_SEARCH_HIDE,
};
enum ExplorerNavigationReadiness {
    EXPLORER_NAV_COLD,
    EXPLORER_NAV_REFRESHING,
    EXPLORER_NAV_CACHED,
};
ExplorerNavigationPresentation *explorer_nav_presentation_new(void);
void explorer_nav_presentation_free(ExplorerNavigationPresentation *state);
ExplorerNavigationPresentationView explorer_nav_presentation_view(const ExplorerNavigationPresentation *state);
uint8_t explorer_nav_search_apply(ExplorerNavigationPresentation *state, uint8_t operation,
                                  ExplorerDirectoryKey root, ExplorerDirectoryKey query);
bool explorer_nav_loading(const ExplorerNavigationPresentation *state);
bool explorer_nav_set_loading(ExplorerNavigationPresentation *state, bool loading);
ExplorerDirectoryKey explorer_nav_load_error(const ExplorerNavigationPresentation *state);
bool explorer_nav_set_load_error(ExplorerNavigationPresentation *state, ExplorerDirectoryKey error);
bool explorer_nav_set_ready(ExplorerNavigationPresentation *state, bool ready);
bool explorer_nav_remote_state(const ExplorerNavigationPresentation *state);
bool explorer_nav_remote_set(ExplorerNavigationPresentation *state, bool remote);
typedef struct ExplorerNavigationListingOptions {
    ExplorerDirectoryKey sort_field;
    bool show_hidden;
    bool sort_ascending;
    bool folders_first;
    bool previews;
} ExplorerNavigationListingOptions;
enum ExplorerNavigationListingOption {
    EXPLORER_LISTING_SHOW_HIDDEN,
    EXPLORER_LISTING_SORT_ASCENDING,
    EXPLORER_LISTING_FOLDERS_FIRST,
    EXPLORER_LISTING_PREVIEWS,
    EXPLORER_LISTING_SORT_FIELD,
};
ExplorerNavigationListingOptions explorer_nav_listing_options(const ExplorerNavigationPresentation *state);
bool explorer_nav_listing_option_set(ExplorerNavigationPresentation *state, uint8_t option,
                                     bool enabled, ExplorerDirectoryKey sort_field);
typedef struct ExplorerNavigationListingPlan {
    uint8_t readiness;
    bool recent;
} ExplorerNavigationListingPlan;
ExplorerNavigationListingPlan explorer_nav_listing_plan(ExplorerDirectoryKey path, bool cached,
                                                         bool refreshing, bool has_rows, bool searching);
int32_t explorer_nav_first_screen_rows(bool ready, int32_t rows);

typedef struct ExplorerSearchPlan {
    ExplorerDirectoryKey root;
    ExplorerDirectoryKey query;
    uint8_t action;
} ExplorerSearchPlan;
enum ExplorerSearchAction { EXPLORER_SEARCH_IGNORE, EXPLORER_SEARCH_RELIST, EXPLORER_SEARCH_DISPATCH };
ExplorerSearchPlan explorer_nav_search_plan(ExplorerDirectoryKey current, ExplorerDirectoryKey root,
                                             ExplorerDirectoryKey query);
typedef struct ExplorerNavigationRefreshPlan {
    ExplorerDirectoryKey path;
    ExplorerDirectoryKey query;
    uint8_t action;
} ExplorerNavigationRefreshPlan;
enum ExplorerNavigationRefreshAction {
    EXPLORER_REFRESH_IGNORE,
    EXPLORER_REFRESH_LIST,
    EXPLORER_REFRESH_SEARCH,
};
/* Views borrow the current path or presentation state until mutation. */
ExplorerNavigationRefreshPlan explorer_nav_refresh_plan(const ExplorerNavigationPresentation *state,
    ExplorerDirectoryKey current, ExplorerDirectoryKey changed, bool from_watcher, bool remote);
bool explorer_nav_cover_candidate(bool empty, bool current, bool cacheable, bool cached);
typedef bool (*ExplorerNavigationResourceDirectory)(void *context, ExplorerDirectoryKey path);
bool explorer_nav_directory_exists(ExplorerDirectoryKey path,
    ExplorerNavigationResourceDirectory resource_directory, void *context);
typedef struct NavigationBreadcrumbs NavigationBreadcrumbs;
typedef struct ExplorerBreadcrumbView {
    ExplorerDirectoryKey label;
    ExplorerDirectoryKey path;
} ExplorerBreadcrumbView;
/* The plan copies the input. Part strings borrow the plan until it is freed. */
NavigationBreadcrumbs *explorer_nav_breadcrumbs_new(ExplorerDirectoryKey path, bool opaque);
void explorer_nav_breadcrumbs_free(NavigationBreadcrumbs *plan);
size_t explorer_nav_breadcrumbs_count(const NavigationBreadcrumbs *plan);
ExplorerBreadcrumbView explorer_nav_breadcrumbs_part(const NavigationBreadcrumbs *plan, size_t index);
#ifdef __cplusplus
}
#endif
#endif
