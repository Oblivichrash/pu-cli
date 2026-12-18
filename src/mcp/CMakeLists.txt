add_library(pu_mcp STATIC
    client.cpp
    error.cpp
    http_transport.cpp
    stdio_transport.cpp
)
target_link_libraries(pu_mcp PUBLIC pu_config)
