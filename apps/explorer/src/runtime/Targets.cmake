add_library(astrea_explorer_startup_trace STATIC
    src/runtime/startup_trace.h
    src/runtime/startup_trace.cpp
)

target_include_directories(astrea_explorer_startup_trace PUBLIC
    src
    PRIVATE "${ASTREA_EXPLORER_CORE_ROOT}/include"
)

target_link_libraries(astrea_explorer_startup_trace PUBLIC
    Qt6::Core
    PRIVATE astrea_explorer_core_link
)

add_library(astrea_explorer_native_runtime STATIC
    src/runtime/explorer_runtime_paths.h
    src/runtime/explorer_runtime_paths.cpp
    src/runtime/astrea_icon_image_provider.h
    src/runtime/astrea_icon_image_provider.cpp
    src/runtime/thumbnail_image_provider.h
    src/runtime/thumbnail_image_provider.cpp
)

target_include_directories(astrea_explorer_native_runtime PUBLIC
    src
    "${ASTREA_EXPLORER_CORE_ROOT}/include"
)

add_dependencies(astrea_explorer_native_runtime astrea_explorer_core)
target_link_libraries(astrea_explorer_native_runtime PUBLIC
    astrea_explorer_core_link
    Qt6::Core
    Qt6::Gui
    Qt6::Quick
    astrea_explorer_native_icons
    astrea_explorer_startup_trace
)
