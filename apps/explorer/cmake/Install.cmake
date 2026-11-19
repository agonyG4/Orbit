# Production installation is rooted at ${CMAKE_INSTALL_PREFIX}/share/Astrea so
# the runtime resolver remains independent of the source checkout. QML is
# installed as source presentation; required Rust and launch artifacts are
# built or copied as part of this production target.
install(TARGETS astrea-explorer
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

set(ASTREA_INSTALL_RUNTIME_ROOT "${CMAKE_INSTALL_DATADIR}/Astrea")
install(DIRECTORY "${ASTREA_EXPLORER_RUNTIME_ROOT}/Apps/Explorer"
    DESTINATION "${ASTREA_INSTALL_RUNTIME_ROOT}/Apps"
    FILES_MATCHING
        PATTERN "*.qml"
        PATTERN "*.js"
        PATTERN "qmldir"
        PATTERN "*.json"
        PATTERN "*.svg"
        PATTERN "*.png"
        PATTERN "*.jpg"
        PATTERN "*.jpeg"
        PATTERN "native" EXCLUDE
        PATTERN "tests" EXCLUDE
        PATTERN "__pycache__" EXCLUDE
        PATTERN "*.pyc" EXCLUDE
        PATTERN "QuickshellComponents" EXCLUDE
        PATTERN "build*" EXCLUDE)
install(DIRECTORY "${ASTREA_EXPLORER_RUNTIME_ROOT}/Core/components"
    DESTINATION "${ASTREA_INSTALL_RUNTIME_ROOT}/Core"
    FILES_MATCHING PATTERN "*.qml" PATTERN "*.js" PATTERN "qmldir"
        PATTERN "*.json" PATTERN "*.svg" PATTERN "*.png" PATTERN "NOTICE"
        PATTERN "__pycache__" EXCLUDE
        PATTERN "*.pyc" EXCLUDE
        PATTERN "*.pyo" EXCLUDE)
install(DIRECTORY "${ASTREA_EXPLORER_RUNTIME_ROOT}/Features/Files"
    DESTINATION "${ASTREA_INSTALL_RUNTIME_ROOT}/Features"
    FILES_MATCHING PATTERN "*.qml" PATTERN "*.js" PATTERN "qmldir"
        PATTERN "__pycache__" EXCLUDE
        PATTERN "*.pyc" EXCLUDE
        PATTERN "*.pyo" EXCLUDE)
install(DIRECTORY "${ASTREA_EXPLORER_RUNTIME_ROOT}/System/i18n"
    DESTINATION "${ASTREA_INSTALL_RUNTIME_ROOT}/System"
    FILES_MATCHING PATTERN "*.qml" PATTERN "*.js" PATTERN "qmldir"
        PATTERN "*.json"
        PATTERN "__pycache__" EXCLUDE
        PATTERN "*.pyc" EXCLUDE
        PATTERN "*.pyo" EXCLUDE)
install(DIRECTORY "${ASTREA_EXPLORER_RUNTIME_ROOT}/Astrea/Components"
    DESTINATION "${ASTREA_INSTALL_RUNTIME_ROOT}/Astrea"
    FILES_MATCHING PATTERN "*.qml" PATTERN "*.js" PATTERN "qmldir"
        PATTERN "*.json" PATTERN "*.svg" PATTERN "*.png" PATTERN "NOTICE"
        PATTERN "__pycache__" EXCLUDE
        PATTERN "*.pyc" EXCLUDE
        PATTERN "*.pyo" EXCLUDE)
install(DIRECTORY "${ASTREA_EXPLORER_RUNTIME_ROOT}/Astrea/Files"
    DESTINATION "${ASTREA_INSTALL_RUNTIME_ROOT}/Astrea"
    FILES_MATCHING PATTERN "*.qml" PATTERN "*.js" PATTERN "qmldir")
install(DIRECTORY "${ASTREA_EXPLORER_RUNTIME_ROOT}/Astrea/I18n"
    DESTINATION "${ASTREA_INSTALL_RUNTIME_ROOT}/Astrea"
    FILES_MATCHING PATTERN "*.qml" PATTERN "*.js" PATTERN "qmldir"
        PATTERN "*.json"
        PATTERN "__pycache__" EXCLUDE
        PATTERN "*.pyc" EXCLUDE
        PATTERN "*.pyo" EXCLUDE)
install(PROGRAMS "${ASTREA_EXPLORER_BACKEND_ARTIFACT}"
    DESTINATION "${ASTREA_INSTALL_RUNTIME_ROOT}/Core/bridge/apps"
    RENAME explorer_backend)
install(PROGRAMS "${ASTREA_EXPLORER_PORTAL_ARTIFACT}"
    DESTINATION "${ASTREA_INSTALL_RUNTIME_ROOT}/bin"
    RENAME astrea-filechooser-portal)
install(PROGRAMS "${ASTREA_EXPLORER_LAUNCH_ARTIFACT}"
    DESTINATION "${ASTREA_INSTALL_RUNTIME_ROOT}/bin"
    RENAME astrea-launch)
install(PROGRAMS "${ASTREA_FILE_ICON_ARTIFACT}"
    DESTINATION "${CMAKE_INSTALL_BINDIR}")
install(FILES "${ASTREA_FILE_ICONS_ROOT}/packaging/astrea-file-icon.thumbnailer"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/thumbnailers")
install(PROGRAMS
    "${ASTREA_EXPLORER_SESSION_SCRIPT}"
    DESTINATION "${ASTREA_INSTALL_RUNTIME_ROOT}/System/services")
