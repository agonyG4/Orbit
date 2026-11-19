qt_add_executable(tst_file_operations_controller
    tests/cpp/tst_file_operations_controller.cpp
)

target_include_directories(tst_file_operations_controller PRIVATE
    src
)

target_link_libraries(tst_file_operations_controller PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Test
    astrea_explorer_native_operations
)

add_test(NAME file_operations_controller COMMAND tst_file_operations_controller)

qt_add_executable(tst_open_with_controller
    tests/cpp/tst_open_with_controller.cpp
)

target_include_directories(tst_open_with_controller PRIVATE
    src
)

target_link_libraries(tst_open_with_controller PRIVATE
    Qt6::Core
    Qt6::Test
    astrea_explorer_native_operations
)

add_test(NAME open_with_controller COMMAND tst_open_with_controller)

qt_add_executable(tst_mime_apps_service
    tests/cpp/tst_mime_apps_service.cpp
)

target_include_directories(tst_mime_apps_service PRIVATE
    src
)

target_link_libraries(tst_mime_apps_service PRIVATE
    Qt6::Core
    Qt6::Test
    astrea_explorer_native_operations
)

add_test(NAME mime_apps_service COMMAND tst_mime_apps_service)

add_test(
    NAME portal_private_dbus
    COMMAND "${ASTREA_DBUS_RUN_SESSION}" --
        "${ASTREA_CARGO_EXECUTABLE}" test
        --manifest-path "${ASTREA_EXPLORER_PORTAL_ROOT}/Cargo.toml"
        --offline tests::private_dbus_request_lifecycle -- --exact)
set_tests_properties(portal_private_dbus PROPERTIES
    WORKING_DIRECTORY "${ASTREA_EXPLORER_PORTAL_ROOT}")

qt_add_executable(tst_portal_controller
    tests/cpp/tst_portal_controller.cpp
)

target_include_directories(tst_portal_controller PRIVATE
    src
)

target_link_libraries(tst_portal_controller PRIVATE
    Qt6::Core
    Qt6::Test
    astrea_explorer_native_operations
)

add_test(NAME portal_controller COMMAND tst_portal_controller)

qt_add_executable(tst_archive_controller
    tests/cpp/tst_archive_controller.cpp
)

target_include_directories(tst_archive_controller PRIVATE
    src
)

target_link_libraries(tst_archive_controller PRIVATE
    Qt6::Core
    Qt6::Test
    astrea_explorer_native_navigation
    astrea_explorer_native_operations
)

add_test(NAME archive_controller COMMAND tst_archive_controller)

qt_add_executable(tst_archive_operation_service
    tests/cpp/tst_archive_operation_service.cpp
)

target_include_directories(tst_archive_operation_service PRIVATE
    src
)

target_link_libraries(tst_archive_operation_service PRIVATE
    Qt6::Core
    Qt6::Test
    astrea_explorer_native_operations
)

add_test(NAME archive_operation_service COMMAND tst_archive_operation_service)

qt_add_executable(tst_directory_metrics_service
    tests/cpp/tst_directory_metrics_service.cpp
)

target_include_directories(tst_directory_metrics_service PRIVATE
    src
)

target_link_libraries(tst_directory_metrics_service PRIVATE
    Qt6::Core
    Qt6::Test
    astrea_explorer_native_operations
)

add_test(NAME directory_metrics_service COMMAND tst_directory_metrics_service)

qt_add_executable(tst_clipboard_service
    tests/cpp/tst_clipboard_service.cpp
)

target_include_directories(tst_clipboard_service PRIVATE
    src
)

target_link_libraries(tst_clipboard_service PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Test
    astrea_explorer_native_clipboard
)

add_test(NAME clipboard_service COMMAND tst_clipboard_service)
set_tests_properties(clipboard_service PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
