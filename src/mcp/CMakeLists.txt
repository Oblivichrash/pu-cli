add_library(pu_mcp STATIC
    client.cpp
    error.cpp
    http_transport.cpp
    stdio_transport.cpp
)
target_include_directories(pu_mcp PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(pu_mcp PUBLIC pu_config pu_core)
