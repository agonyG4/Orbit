qt_add_executable(tst_settings_service
    tests/cpp/tst_settings_service.cpp
)

target_include_directories(tst_settings_service PRIVATE
    src
)

target_link_libraries(tst_settings_service PRIVATE
    Qt6::Core
    Qt6::Test
    astrea_explorer_native_settings
)

add_test(NAME settings_service COMMAND tst_settings_service)

qt_add_executable(tst_launch_service
    tests/cpp/tst_launch_service.cpp
)

target_include_directories(tst_launch_service PRIVATE
    src
)

target_link_libraries(tst_launch_service PRIVATE
    Qt6::Core
    Qt6::Test
    astrea_explorer_native_launch
)

add_dependencies(tst_launch_service astrea_explorer_rust_components)
target_compile_definitions(tst_launch_service PRIVATE
    ASTREA_LAUNCH_ARTIFACT="${ASTREA_EXPLORER_LAUNCH_ARTIFACT}")

add_test(NAME launch_service COMMAND tst_launch_service)

qt_add_executable(tst_windows_launch_controller
    tests/cpp/tst_windows_launch_controller.cpp
)

target_include_directories(tst_windows_launch_controller PRIVATE
    src
)

target_link_libraries(tst_windows_launch_controller PRIVATE
    Qt6::Core
    Qt6::Test
    astrea_explorer_native_launch
)

add_test(NAME windows_launch_controller COMMAND tst_windows_launch_controller)

add_test(
    NAME launch_provider
    COMMAND "${ASTREA_CARGO_EXECUTABLE}" test
        --manifest-path "${ASTREA_EXPLORER_LAUNCH_ROOT}/Cargo.toml"
        --offline)
set_tests_properties(launch_provider PROPERTIES
    WORKING_DIRECTORY "${ASTREA_EXPLORER_LAUNCH_ROOT}")

qt_add_executable(tst_icon_theme_service
    tests/cpp/tst_icon_theme_service.cpp
)

target_include_directories(tst_icon_theme_service PRIVATE
    src
)

target_link_libraries(tst_icon_theme_service PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Test
    astrea_explorer_native_icons
)

add_test(NAME icon_theme_service COMMAND tst_icon_theme_service)
