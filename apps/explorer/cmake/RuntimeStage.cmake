file(GLOB_RECURSE ASTREA_EXPLORER_RUNTIME_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/qml/*"
    "${CMAKE_SOURCE_DIR}/shared/qml/Astrea/*"
    "${CMAKE_SOURCE_DIR}/services/session/astrea-services.sh")

set(ASTREA_EXPLORER_RUNTIME_STAMP
    "${ASTREA_EXPLORER_RUNTIME_ROOT}/.orbit-runtime-staged")
add_custom_command(
    OUTPUT "${ASTREA_EXPLORER_RUNTIME_STAMP}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory
        "${ASTREA_EXPLORER_RUNTIME_ROOT}/Apps"
    COMMAND "${CMAKE_COMMAND}" -E make_directory
        "${ASTREA_EXPLORER_RUNTIME_ROOT}/Core"
    COMMAND "${CMAKE_COMMAND}" -E make_directory
        "${ASTREA_EXPLORER_RUNTIME_ROOT}/Features"
    COMMAND "${CMAKE_COMMAND}" -E make_directory
        "${ASTREA_EXPLORER_RUNTIME_ROOT}/System"
    COMMAND "${CMAKE_COMMAND}" -E make_directory
        "${ASTREA_EXPLORER_RUNTIME_ROOT}/Astrea"
    COMMAND "${CMAKE_COMMAND}" -E remove_directory
        "${ASTREA_EXPLORER_RUNTIME_ROOT}/Apps/Explorer/compatibility"
    COMMAND "${CMAKE_COMMAND}" -E rm -f
        "${ASTREA_EXPLORER_RUNTIME_ROOT}/Apps/Explorer/state/SelectionState.qml"
        "${ASTREA_EXPLORER_RUNTIME_ROOT}/Apps/Explorer/state/NavigationState.qml"
        "${ASTREA_EXPLORER_RUNTIME_ROOT}/Apps/Explorer/state/RecentState.qml"
        "${ASTREA_EXPLORER_RUNTIME_ROOT}/Apps/Explorer/components/common/CompressArchiveDialog.qml"
        "${ASTREA_EXPLORER_RUNTIME_ROOT}/Apps/Explorer/components/common/OperationProgressPresenter.qml"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/qml"
        "${ASTREA_EXPLORER_RUNTIME_ROOT}/Apps/Explorer"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
        "${CMAKE_SOURCE_DIR}/shared/qml/Astrea/Components"
        "${ASTREA_EXPLORER_RUNTIME_ROOT}/Core/components"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
        "${CMAKE_SOURCE_DIR}/shared/qml/Astrea/Components"
        "${ASTREA_EXPLORER_RUNTIME_ROOT}/Astrea/Components"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
        "${CMAKE_SOURCE_DIR}/shared/qml/Astrea/Files"
        "${ASTREA_EXPLORER_RUNTIME_ROOT}/Features/Files"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
        "${CMAKE_SOURCE_DIR}/shared/qml/Astrea/Files"
        "${ASTREA_EXPLORER_RUNTIME_ROOT}/Astrea/Files"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
        "${CMAKE_SOURCE_DIR}/shared/qml/Astrea/I18n"
        "${ASTREA_EXPLORER_RUNTIME_ROOT}/System/i18n"
    COMMAND "${CMAKE_COMMAND}" -E copy_directory
        "${CMAKE_SOURCE_DIR}/shared/qml/Astrea/I18n"
        "${ASTREA_EXPLORER_RUNTIME_ROOT}/Astrea/I18n"
    COMMAND "${CMAKE_COMMAND}" -E make_directory
        "${ASTREA_EXPLORER_RUNTIME_ROOT}/System/services"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${ASTREA_EXPLORER_SESSION_SCRIPT}"
        "${ASTREA_EXPLORER_RUNTIME_ROOT}/System/services/astrea-services.sh"
    COMMAND "${CMAKE_COMMAND}" -E make_directory
        "${ASTREA_EXPLORER_RUNTIME_ROOT}/Core/bridge/apps"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${ASTREA_EXPLORER_BACKEND_ARTIFACT}"
        "${ASTREA_EXPLORER_RUNTIME_ROOT}/Core/bridge/apps/explorer_backend"
    COMMAND "${CMAKE_COMMAND}" -E make_directory
        "${ASTREA_EXPLORER_RUNTIME_ROOT}/bin"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${ASTREA_EXPLORER_PORTAL_ARTIFACT}"
        "${ASTREA_EXPLORER_RUNTIME_ROOT}/bin/astrea-filechooser-portal"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${ASTREA_EXPLORER_LAUNCH_ARTIFACT}"
        "${ASTREA_EXPLORER_RUNTIME_ROOT}/bin/astrea-launch"
    COMMAND "${CMAKE_COMMAND}" -E touch "${ASTREA_EXPLORER_RUNTIME_STAMP}"
    DEPENDS
        ${ASTREA_EXPLORER_RUNTIME_SOURCES}
        astrea_explorer_rust_components
    COMMENT "Staging the Orbit development runtime"
    VERBATIM)

add_custom_target(astrea_explorer_runtime_stage
    DEPENDS "${ASTREA_EXPLORER_RUNTIME_STAMP}")
