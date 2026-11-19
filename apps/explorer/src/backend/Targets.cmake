add_library(astrea_explorer_native_backend STATIC
    src/backend/backend_types.h
    src/backend/backend_protocol_bridge.h
    src/backend/backend_transport.h
    src/backend/persistent_worker_transport.h
    src/backend/persistent_worker_transport.cpp
    src/backend/one_shot_cli_transport.h
    src/backend/one_shot_cli_transport.cpp
    src/backend/rust_backend_client.h
    src/backend/rust_backend_client.cpp
    src/backend/fake_backend_client.h
    src/backend/fake_backend_client.cpp
    src/models/directory_model.h
    src/models/directory_model.cpp
    src/models/sidebar_favorites_model.h
    src/models/sidebar_favorites_model.cpp
)

target_include_directories(astrea_explorer_native_backend PUBLIC
    src
    "${ASTREA_EXPLORER_CORE_ROOT}/include"
)

add_dependencies(astrea_explorer_native_backend astrea_explorer_core)

target_link_libraries(astrea_explorer_native_backend PUBLIC
    Qt6::Core
    astrea_explorer_startup_trace
    astrea_explorer_core_link
)
