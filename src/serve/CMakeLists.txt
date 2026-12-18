add_library(pu_serve STATIC
    error.cpp
    error_status.cpp
    output_frames.cpp
    serve_http_routes.cpp
    serve_server.cpp
    serve_runner.cpp
    serve_websocket.cpp
)
target_link_libraries(pu_serve PUBLIC pu_runtime)
