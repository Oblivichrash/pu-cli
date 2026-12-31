add_library(pu_serve STATIC
    error.cpp
    output_frames.cpp
    serve_api_routes.cpp
    serve_http_routes.cpp
    serve_server.cpp
    serve_runner.cpp
    serve_settings_routes.cpp
    serve_websocket.cpp
)
target_include_directories(pu_serve PRIVATE ${PROJECT_SOURCE_DIR}/src)
# The routes answer `/api/products` and `/api/catalogue` by walking the product
# table and the protocol specs directly.
target_link_libraries(pu_serve PUBLIC pu_runtime pu_llm pu_product_registry)
