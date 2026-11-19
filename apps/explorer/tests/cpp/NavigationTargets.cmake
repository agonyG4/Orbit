qt_add_executable(tst_navigation_controller
    tests/cpp/tst_navigation_controller.cpp
)

target_include_directories(tst_navigation_controller PRIVATE
    src
)

target_link_libraries(tst_navigation_controller PRIVATE
    Qt6::Core
    Qt6::Test
    astrea_explorer_native_navigation
)

add_test(NAME navigation_controller COMMAND tst_navigation_controller)

qt_add_executable(tst_explorer_settings_controller
    tests/cpp/tst_explorer_settings_controller.cpp
)

target_include_directories(tst_explorer_settings_controller PRIVATE
    src
)

target_link_libraries(tst_explorer_settings_controller PRIVATE
    Qt6::Core
    Qt6::Test
    astrea_explorer_native_navigation
)

add_test(NAME explorer_settings_controller COMMAND tst_explorer_settings_controller)

qt_add_executable(tst_sidebar_favorites_controller
    tests/cpp/tst_sidebar_favorites_controller.cpp
)

target_include_directories(tst_sidebar_favorites_controller PRIVATE
    src
)

target_link_libraries(tst_sidebar_favorites_controller PRIVATE
    Qt6::Core
    Qt6::Test
    astrea_explorer_native_navigation
)

add_test(NAME sidebar_favorites_controller COMMAND tst_sidebar_favorites_controller)

qt_add_executable(tst_selection_controller
    tests/cpp/tst_selection_controller.cpp
)

target_include_directories(tst_selection_controller PRIVATE
    src
)

target_link_libraries(tst_selection_controller PRIVATE
    Qt6::Core
    Qt6::Qml
    Qt6::Test
    astrea_explorer_native_navigation
    astrea_explorer_native_operations
)

add_test(NAME selection_controller COMMAND tst_selection_controller)

qt_add_executable(tst_recent_controller
    tests/cpp/tst_recent_controller.cpp
)

target_include_directories(tst_recent_controller PRIVATE
    src
)

target_link_libraries(tst_recent_controller PRIVATE
    Qt6::Core
    Qt6::Test
    astrea_explorer_native_navigation
)

add_test(NAME recent_controller COMMAND tst_recent_controller)

qt_add_executable(tst_recent_store
    tests/cpp/tst_recent_store.cpp
)

target_include_directories(tst_recent_store PRIVATE
    src
)

target_link_libraries(tst_recent_store PRIVATE
    Qt6::Core
    Qt6::Test
    astrea_explorer_native_recent
)

add_test(NAME recent_store COMMAND tst_recent_store)

qt_add_executable(tst_preview_controller
    tests/cpp/tst_preview_controller.cpp
)

target_include_directories(tst_preview_controller PRIVATE
    src
)

target_link_libraries(tst_preview_controller PRIVATE
    Qt6::Core
    Qt6::Test
    astrea_explorer_native_navigation
)

add_test(NAME preview_controller COMMAND tst_preview_controller)

qt_add_executable(tst_device_controller
    tests/cpp/tst_device_controller.cpp
)

target_include_directories(tst_device_controller PRIVATE
    src
)

target_link_libraries(tst_device_controller PRIVATE
    Qt6::Core
    Qt6::Test
    astrea_explorer_native_navigation
)

add_test(NAME device_controller COMMAND tst_device_controller)

qt_add_executable(tst_app_state_facade
    tests/cpp/tst_app_state_facade.cpp
)

target_include_directories(tst_app_state_facade PRIVATE
    src
)

target_link_libraries(tst_app_state_facade PRIVATE
    Qt6::Core
    Qt6::Test
    astrea_explorer_native_navigation
    astrea_explorer_native_settings
    astrea_explorer_native_operations
)

add_test(NAME app_state_facade COMMAND tst_app_state_facade)

foreach(thumbnail_test IN ITEMS thumbnail_preparation_policy thumbnail_preparation_controller)
    qt_add_executable(tst_${thumbnail_test} tests/cpp/tst_${thumbnail_test}.cpp)
    target_include_directories(tst_${thumbnail_test} PRIVATE src)
    target_link_libraries(tst_${thumbnail_test} PRIVATE Qt6::Core Qt6::Test astrea_explorer_native_navigation)
    add_test(NAME ${thumbnail_test} COMMAND tst_${thumbnail_test})
endforeach()
