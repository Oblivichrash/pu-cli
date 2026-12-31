add_library(pu_product_anthropic STATIC descriptor.cpp)
target_include_directories(pu_product_anthropic PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(pu_product_anthropic PUBLIC pu_core)
