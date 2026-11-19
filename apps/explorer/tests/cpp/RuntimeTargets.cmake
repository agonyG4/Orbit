qt_add_executable(tst_runtime_paths
    tests/cpp/tst_runtime_paths.cpp
)

target_include_directories(tst_runtime_paths PRIVATE
    src
)

target_link_libraries(tst_runtime_paths PRIVATE
    Qt6::Core
    Qt6::Test
    astrea_explorer_native_runtime
)

add_test(NAME runtime_paths COMMAND tst_runtime_paths)

qt_add_executable(tst_icon_image_provider
    tests/cpp/tst_icon_image_provider.cpp
)

target_include_directories(tst_icon_image_provider PRIVATE
    src
)

target_link_libraries(tst_icon_image_provider PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Quick
    Qt6::Test
    astrea_explorer_native_runtime
)

add_test(NAME icon_image_provider COMMAND tst_icon_image_provider)
