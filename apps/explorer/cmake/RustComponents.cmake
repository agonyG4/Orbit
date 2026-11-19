find_library(ASTREA_PCRE2_16_LIBRARY NAMES pcre2-16 REQUIRED)

set(ASTREA_EXPLORER_BACKEND_ROOT "${CMAKE_SOURCE_DIR}/apps/explorer/backend")
set(ASTREA_EXPLORER_CORE_ROOT "${CMAKE_SOURCE_DIR}/apps/explorer/core")
set(ASTREA_EXPLORER_PORTAL_ROOT "${CMAKE_SOURCE_DIR}/services/filechooser-portal")
set(ASTREA_EXPLORER_LAUNCH_ROOT "${CMAKE_SOURCE_DIR}/services/launch")
set(ASTREA_FILE_ICONS_ROOT "${CMAKE_SOURCE_DIR}/services/file-icons")

if (CMAKE_BUILD_TYPE STREQUAL "Release" OR CMAKE_BUILD_TYPE STREQUAL "RelWithDebInfo")
    set(ASTREA_RUST_PROFILE_DIR release)
else()
    set(ASTREA_RUST_PROFILE_DIR debug)
endif()

set(ASTREA_RUST_TARGET_DIR "${CMAKE_CURRENT_BINARY_DIR}/cargo-target")
set(ASTREA_EXPLORER_BACKEND_ARTIFACT
    "${ASTREA_RUST_TARGET_DIR}/${ASTREA_RUST_PROFILE_DIR}/explorer_backend")
set(ASTREA_EXPLORER_PORTAL_ARTIFACT
    "${ASTREA_RUST_TARGET_DIR}/${ASTREA_RUST_PROFILE_DIR}/astrea-filechooser-portal")
set(ASTREA_EXPLORER_LAUNCH_ARTIFACT
    "${ASTREA_RUST_TARGET_DIR}/${ASTREA_RUST_PROFILE_DIR}/astrea-launch")
set(ASTREA_FILE_ICON_ARTIFACT
    "${ASTREA_RUST_TARGET_DIR}/${ASTREA_RUST_PROFILE_DIR}/astrea-file-icon")
set(ASTREA_EXPLORER_CORE_ARTIFACT
    "${ASTREA_RUST_TARGET_DIR}/${ASTREA_RUST_PROFILE_DIR}/${CMAKE_STATIC_LIBRARY_PREFIX}explorer_core${CMAKE_STATIC_LIBRARY_SUFFIX}")

orbit_add_rust_package(
    TARGET astrea_explorer_backend
    PACKAGE explorer_backend
    MANIFEST_DIR "${ASTREA_EXPLORER_BACKEND_ROOT}"
    DEPENDENCY_DIRS "${ASTREA_FILE_ICONS_ROOT}"
    ARTIFACT "${ASTREA_EXPLORER_BACKEND_ARTIFACT}")

orbit_add_rust_package(
    TARGET astrea_explorer_portal
    PACKAGE astrea-filechooser-portal
    MANIFEST_DIR "${ASTREA_EXPLORER_PORTAL_ROOT}"
    ARTIFACT "${ASTREA_EXPLORER_PORTAL_ARTIFACT}")

orbit_add_rust_package(
    TARGET astrea_explorer_launch
    PACKAGE astrea-launch
    MANIFEST_DIR "${ASTREA_EXPLORER_LAUNCH_ROOT}"
    ARTIFACT "${ASTREA_EXPLORER_LAUNCH_ARTIFACT}")

orbit_add_rust_package(
    TARGET astrea_file_icon
    PACKAGE astrea-file-icons
    MANIFEST_DIR "${ASTREA_FILE_ICONS_ROOT}"
    ARTIFACT "${ASTREA_FILE_ICON_ARTIFACT}")

orbit_add_rust_package(
    TARGET astrea_explorer_core
    PACKAGE explorer_core
    MANIFEST_DIR "${ASTREA_EXPLORER_CORE_ROOT}"
    ARTIFACT "${ASTREA_EXPLORER_CORE_ARTIFACT}")

add_library(astrea_explorer_core_link INTERFACE)
add_dependencies(astrea_explorer_core_link astrea_explorer_core)
target_link_libraries(astrea_explorer_core_link INTERFACE
    "${ASTREA_EXPLORER_CORE_ARTIFACT}"
    "${ASTREA_PCRE2_16_LIBRARY}"
    ${CMAKE_DL_LIBS}
)

add_custom_target(astrea_explorer_rust_components
    DEPENDS
        astrea_explorer_backend
        astrea_explorer_portal
        astrea_explorer_launch
        astrea_file_icon
        astrea_explorer_core)
