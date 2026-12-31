add_library(pu_product_nim STATIC descriptor.cpp)
target_include_directories(pu_product_nim PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(pu_product_nim PUBLIC pu_core)
