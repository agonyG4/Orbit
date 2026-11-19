add_library(astrea_explorer_native_navigation STATIC
    src/services/directory_watch_service.h
    src/services/directory_watch_service.cpp
    src/controllers/navigation_controller.h
    src/controllers/navigation_controller.cpp
    src/controllers/selection_controller.h
    src/controllers/selection_controller.cpp
    src/services/thumbnail_preparation_policy.h
    src/services/thumbnail_preparation_policy.cpp
    src/controllers/thumbnail_preparation_controller.h
    src/controllers/thumbnail_preparation_controller.cpp
    src/controllers/preview_controller.h
    src/controllers/preview_controller.cpp
    src/controllers/device_controller.h
    src/controllers/device_controller.cpp
    src/controllers/explorer_settings_controller.h
    src/controllers/explorer_settings_controller.cpp
    src/controllers/sidebar_favorites_controller.h
    src/controllers/sidebar_favorites_controller.cpp
    src/controllers/archive_controller.h
    src/controllers/archive_controller.cpp
    src/controllers/app_state_facade.h
    src/controllers/app_state_facade.cpp
)

target_include_directories(astrea_explorer_native_navigation PUBLIC
    src
    "${ASTREA_EXPLORER_CORE_ROOT}/include"
)

add_dependencies(astrea_explorer_native_navigation astrea_explorer_core)

target_link_libraries(astrea_explorer_native_navigation PUBLIC
    Qt6::Core
    Qt6::Concurrent
    astrea_explorer_native_backend
    astrea_explorer_native_icons
    astrea_explorer_native_settings
    astrea_explorer_native_operations
    astrea_explorer_native_recent
    astrea_explorer_native_runtime
    astrea_explorer_core_link
)
