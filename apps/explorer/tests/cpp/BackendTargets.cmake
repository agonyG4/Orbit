qt_add_executable(tst_backend_client
    tests/cpp/tst_backend_client.cpp
)

target_include_directories(tst_backend_client PRIVATE
    src
)

target_link_libraries(tst_backend_client PRIVATE
    Qt6::Core
    Qt6::Test
    astrea_explorer_native_backend
)

add_test(NAME backend_client COMMAND tst_backend_client)

qt_add_executable(tst_persistent_worker_transport
    tests/cpp/tst_persistent_worker_transport.cpp
)

target_include_directories(tst_persistent_worker_transport PRIVATE
    src
)

target_link_libraries(tst_persistent_worker_transport PRIVATE
    Qt6::Core
    Qt6::Test
    astrea_explorer_native_backend
)

add_test(NAME persistent_worker_transport COMMAND tst_persistent_worker_transport)

qt_add_executable(tst_directory_model
    tests/cpp/tst_directory_model.cpp
)

target_include_directories(tst_directory_model PRIVATE
    src
)

target_link_libraries(tst_directory_model PRIVATE
    Qt6::Core
    Qt6::Test
    astrea_explorer_native_backend
)

add_test(NAME directory_model COMMAND tst_directory_model)

qt_add_executable(tst_sidebar_favorites_model
    tests/cpp/tst_sidebar_favorites_model.cpp
)

target_include_directories(tst_sidebar_favorites_model PRIVATE
    src
)

target_link_libraries(tst_sidebar_favorites_model PRIVATE
    Qt6::Core
    Qt6::Test
    astrea_explorer_native_backend
)

add_test(NAME sidebar_favorites_model COMMAND tst_sidebar_favorites_model)
