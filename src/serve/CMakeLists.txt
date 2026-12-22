add_library(pu_serve STATIC
    error.cpp
    output_frames.cpp
    serve_http_routes.cpp
    serve_server.cpp
    serve_runner.cpp
    serve_websocket.cpp
)
target_include_directories(pu_serve PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(pu_serve PUBLIC pu_runtime)
