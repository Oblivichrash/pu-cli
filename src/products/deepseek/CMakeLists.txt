add_library(pu_product_deepseek STATIC descriptor.cpp)
target_include_directories(pu_product_deepseek PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(pu_product_deepseek PUBLIC pu_core)
