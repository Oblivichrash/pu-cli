add_library(pu_product_openai STATIC descriptor.cpp)
target_include_directories(pu_product_openai PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(pu_product_openai PUBLIC pu_core)
