qt_add_executable(tst_native_bootstrap
    tst_native_bootstrap.cpp
)

target_link_libraries(tst_native_bootstrap PRIVATE
    Qt6::Core
    Qt6::Test
)

target_compile_definitions(tst_native_bootstrap PRIVATE
    ASTREA_EXPLORER_BIN="${ASTREA_EXPLORER_BIN}"
    ASTREA_EXPLORER_RUNTIME_ROOT="${ASTREA_EXPLORER_RUNTIME_ROOT}"
)
add_dependencies(tst_native_bootstrap astrea-explorer)

add_test(NAME native_bootstrap COMMAND tst_native_bootstrap)

qt_add_executable(tst_real_main_qml
    tst_real_main_qml.cpp
)

target_link_libraries(tst_real_main_qml PRIVATE
    Qt6::Core
    Qt6::Test
)

target_compile_definitions(tst_real_main_qml PRIVATE
    ASTREA_EXPLORER_BIN="${ASTREA_EXPLORER_BIN}"
    ASTREA_EXPLORER_RUNTIME_ROOT="${ASTREA_EXPLORER_RUNTIME_ROOT}"
)
add_dependencies(tst_real_main_qml astrea-explorer)

add_test(NAME real_main_qml COMMAND tst_real_main_qml)

qt_add_executable(tst_operation_progress_presenter
    tst_operation_progress_presenter.cpp
)

target_link_libraries(tst_operation_progress_presenter PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Qml
    Qt6::Quick
    Qt6::Test
)

target_compile_definitions(tst_operation_progress_presenter PRIVATE
    ASTREA_EXPLORER_RUNTIME_ROOT="${ASTREA_EXPLORER_RUNTIME_ROOT}"
)

add_test(NAME operation_progress_presenter COMMAND tst_operation_progress_presenter)
set_tests_properties(operation_progress_presenter PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)

qt_add_executable(tst_app_state_compatibility
    tst_app_state_compatibility.cpp
)

target_include_directories(tst_app_state_compatibility PRIVATE
    ../../src
)

target_link_libraries(tst_app_state_compatibility PRIVATE
    Qt6::Core
    Qt6::Qml
    Qt6::Test
    astrea_explorer_native_navigation
    astrea_explorer_native_operations
)

target_compile_definitions(tst_app_state_compatibility PRIVATE
    ASTREA_EXPLORER_RUNTIME_ROOT="${ASTREA_EXPLORER_RUNTIME_ROOT}"
    ASTREA_EXPLORER_NATIVE_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/../../src"
)

add_test(NAME app_state_compatibility COMMAND tst_app_state_compatibility)

qt_add_executable(tst_recent_persistence
    tst_recent_persistence.cpp
)

target_link_libraries(tst_recent_persistence PRIVATE
    Qt6::Core
    Qt6::Qml
    Qt6::Test
)

target_compile_definitions(tst_recent_persistence PRIVATE
    ASTREA_EXPLORER_RUNTIME_ROOT="${ASTREA_EXPLORER_RUNTIME_ROOT}"
)

add_test(NAME recent_persistence COMMAND tst_recent_persistence)

qt_add_executable(tst_qml_warning_lifetime
    tst_qml_warning_lifetime.cpp
)

target_link_libraries(tst_qml_warning_lifetime PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Qml
    Qt6::Test
)

add_test(NAME qml_warning_lifetime COMMAND tst_qml_warning_lifetime)
set_tests_properties(qml_warning_lifetime PROPERTIES
    ENVIRONMENT "ASTREA_EXPLORER_NATIVE_SOURCE_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/../../src"
)

qt_add_executable(tst_window_chrome tst_window_chrome.cpp)
target_link_libraries(tst_window_chrome PRIVATE Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Test)
target_compile_definitions(tst_window_chrome PRIVATE
    ASTREA_EXPLORER_QML_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/../../qml"
    ASTREA_SHARED_QML_ROOT="${CMAKE_SOURCE_DIR}/shared/qml/Astrea/Components")
add_test(NAME window_chrome COMMAND tst_window_chrome)
set_tests_properties(window_chrome PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# Runtime tests reset Qt's private pixmap cache to model eviction between folder visits.
find_package(Qt6 COMPONENTS QuickPrivate REQUIRED)

qt_add_executable(tst_icon_view_runtime tst_icon_view_runtime.cpp)
target_include_directories(tst_icon_view_runtime PRIVATE ../../src)
target_link_libraries(tst_icon_view_runtime PRIVATE
    Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickPrivate Qt6::Test
    astrea_explorer_native_navigation astrea_explorer_native_operations astrea_explorer_native_runtime)
target_compile_definitions(tst_icon_view_runtime PRIVATE
    ASTREA_EXPLORER_RUNTIME_ROOT="${ASTREA_EXPLORER_RUNTIME_ROOT}")
add_dependencies(tst_icon_view_runtime astrea_explorer_runtime_stage)
add_test(NAME icon_view_runtime COMMAND tst_icon_view_runtime)
set_tests_properties(icon_view_runtime PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

qt_add_executable(tst_compress_dialog_runtime tst_compress_dialog_runtime.cpp)
target_include_directories(tst_compress_dialog_runtime PRIVATE ../../src)
target_link_libraries(tst_compress_dialog_runtime PRIVATE
    Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Test
    astrea_explorer_native_navigation astrea_explorer_native_operations astrea_explorer_native_runtime
    astrea_explorer_native_backend)
target_compile_definitions(tst_compress_dialog_runtime PRIVATE
    ASTREA_EXPLORER_RUNTIME_ROOT="${ASTREA_EXPLORER_RUNTIME_ROOT}")
add_dependencies(tst_compress_dialog_runtime astrea_explorer_runtime_stage)
add_test(NAME compress_dialog_runtime COMMAND tst_compress_dialog_runtime)
set_tests_properties(compress_dialog_runtime PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

qt_add_executable(tst_thumbnail_image_provider tst_thumbnail_image_provider.cpp)
target_include_directories(tst_thumbnail_image_provider PRIVATE ../../src)
target_link_libraries(tst_thumbnail_image_provider PRIVATE Qt6::Test astrea_explorer_native_runtime)
add_test(NAME thumbnail_image_provider COMMAND tst_thumbnail_image_provider)
