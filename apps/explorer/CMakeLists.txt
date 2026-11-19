include(GNUInstallDirs)
find_program(ASTREA_DBUS_RUN_SESSION dbus-run-session REQUIRED)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
set(ASTREA_EXPLORER_BIN "${CMAKE_BINARY_DIR}/astrea-explorer")
set(ASTREA_EXPLORER_RUNTIME_ROOT "${CMAKE_CURRENT_BINARY_DIR}/runtime/Astrea")
set(ASTREA_EXPLORER_SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}")
set(ASTREA_EXPLORER_SESSION_SCRIPT "${CMAKE_SOURCE_DIR}/services/session/astrea-services.sh")

# Includes retain the Explorer source and binary directory for relative paths,
# generated Qt files, and the development runtime.
include(cmake/RustComponents.cmake)
include(cmake/RuntimeStage.cmake)
include(src/backend/Targets.cmake)
include(src/runtime/Targets.cmake)
include(src/services/Targets.cmake)
include(src/controllers/Targets.cmake)

qt_add_executable(astrea-explorer
    src/main.cpp
    src/explorer_application.cpp
    src/explorer_application.h
)

add_dependencies(astrea-explorer
    astrea_explorer_rust_components
    astrea_explorer_runtime_stage)

target_compile_definitions(astrea-explorer PRIVATE
    ASTREA_ORBIT_DEVELOPMENT_RUNTIME_ROOT="${ASTREA_EXPLORER_RUNTIME_ROOT}"
)

target_include_directories(astrea-explorer PRIVATE
    src
)

target_link_libraries(astrea-explorer PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Qml
    Qt6::Quick
    Qt6::QuickControls2
    astrea_explorer_native_backend
    astrea_explorer_native_runtime
)
target_link_libraries(astrea-explorer PRIVATE
    astrea_explorer_native_navigation
    astrea_explorer_native_settings
    astrea_explorer_native_operations
    astrea_explorer_native_clipboard
)

qt_add_qml_module(astrea-explorer
    URI Astrea.Explorer.Native
    VERSION 1.0
    QML_FILES
        qml/native/NativeBootstrap.qml
)

include(tests/cpp/BackendTargets.cmake)
include(tests/cpp/OperationsTargets.cmake)
include(tests/cpp/NavigationTargets.cmake)
include(tests/cpp/ServiceTargets.cmake)
include(tests/cpp/RuntimeTargets.cmake)
include(tests/parity/Targets.cmake)
add_subdirectory(tests/cpp)

include(cmake/Install.cmake)
