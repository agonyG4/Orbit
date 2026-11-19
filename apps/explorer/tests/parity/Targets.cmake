qt_add_executable(tst_shadow_parity
    tests/parity/fixture_tree.h
    tests/parity/fixture_tree.cpp
    tests/parity/native_oracle.h
    tests/parity/native_oracle.cpp
    tests/parity/parity_snapshot.h
    tests/parity/parity_snapshot.cpp
    tests/cpp/tst_shadow_parity.cpp
)

target_include_directories(tst_shadow_parity PRIVATE
    src
    tests
)

target_compile_definitions(tst_shadow_parity PRIVATE
    ASTREA_EXPLORER_PARITY_BACKEND="${ASTREA_EXPLORER_BACKEND_ARTIFACT}"
)

target_link_libraries(tst_shadow_parity PRIVATE
    Qt6::Core
    Qt6::Test
    astrea_explorer_native_navigation
)

add_test(NAME shadow_parity COMMAND tst_shadow_parity)
