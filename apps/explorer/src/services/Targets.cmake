add_library(astrea_explorer_native_icons STATIC
    src/services/freedesktop_icon_theme_catalog.h
    src/services/freedesktop_icon_theme_catalog.cpp
    src/services/icon_theme_service.h
    src/services/icon_theme_service.cpp
)

target_include_directories(astrea_explorer_native_icons PUBLIC
    src
)

target_link_libraries(astrea_explorer_native_icons PUBLIC
    AstreaSDK::Core
    Qt6::Core
    Qt6::Gui
)

add_library(astrea_explorer_native_operations STATIC
    src/controllers/file_operations_controller.h
    src/controllers/file_operations_controller.cpp
    src/controllers/open_with_controller.h
    src/controllers/open_with_controller.cpp
    src/controllers/portal_controller.h
    src/controllers/portal_controller.cpp
    src/services/file_operation_service.h
    src/services/file_operation_service.cpp
    src/services/archive_operation_service.h
    src/services/archive_operation_service.cpp
    src/services/directory_metrics_service.h
    src/services/directory_metrics_service.cpp
    src/services/filesystem_service.h
    src/services/filesystem_service.cpp
    src/services/desktop_file_id.h
    src/services/desktop_file_id.cpp
    src/services/desktop_core_bridge.h
    src/services/xdg_paths.h
    src/services/xdg_paths.cpp
    src/services/desktop_application_catalog.h
    src/services/desktop_application_catalog.cpp
    src/services/mime_apps_service.h
    src/services/mime_apps_service.cpp
    src/services/wallpaper_service.h
    src/services/wallpaper_service.cpp
)

target_include_directories(astrea_explorer_native_operations PUBLIC
    src
    "${ASTREA_EXPLORER_CORE_ROOT}/include"
)

add_dependencies(astrea_explorer_native_operations astrea_explorer_core)

target_link_libraries(astrea_explorer_native_operations PUBLIC
    Qt6::Core
    astrea_explorer_native_backend
    astrea_explorer_native_launch
    astrea_explorer_native_clipboard
    astrea_explorer_core_link
)

add_library(astrea_explorer_native_settings STATIC
    src/services/settings_service.h
    src/services/settings_service.cpp
)

target_include_directories(astrea_explorer_native_settings PUBLIC
    src
    "${ASTREA_EXPLORER_CORE_ROOT}/include"
)

add_dependencies(astrea_explorer_native_settings astrea_explorer_core)
target_link_libraries(astrea_explorer_native_settings PUBLIC
    Qt6::Core
    astrea_explorer_core_link
)

add_library(astrea_explorer_native_clipboard STATIC
    src/services/clipboard_service.h
    src/services/clipboard_service.cpp
    src/services/file_uri_list.h
    src/services/file_uri_list.cpp
)

target_include_directories(astrea_explorer_native_clipboard PUBLIC
    src
    "${ASTREA_EXPLORER_CORE_ROOT}/include"
)

add_dependencies(astrea_explorer_native_clipboard astrea_explorer_core)
target_link_libraries(astrea_explorer_native_clipboard PUBLIC
    astrea_explorer_core_link
    Qt6::Core
    Qt6::Gui
)

add_library(astrea_explorer_native_launch STATIC
    src/services/launch_service.h
    src/services/launch_service.cpp
    src/services/windows_launch_controller.h
    src/services/windows_launch_controller.cpp
)

target_include_directories(astrea_explorer_native_launch PUBLIC
    src
    "${ASTREA_EXPLORER_CORE_ROOT}/include"
)

add_dependencies(astrea_explorer_native_launch astrea_explorer_core)
target_link_libraries(astrea_explorer_native_launch PUBLIC
    Qt6::Core
    astrea_explorer_core_link
)

add_library(astrea_explorer_native_recent STATIC
    src/services/recent_store.h
    src/services/recent_store.cpp
    src/controllers/recent_controller.h
    src/controllers/recent_controller.cpp
)

target_include_directories(astrea_explorer_native_recent PUBLIC
    src
    "${ASTREA_EXPLORER_CORE_ROOT}/include"
)

add_dependencies(astrea_explorer_native_recent astrea_explorer_core)

target_link_libraries(astrea_explorer_native_recent PUBLIC
    Qt6::Core
    astrea_explorer_native_backend
    astrea_explorer_native_operations
    astrea_explorer_core_link
)
