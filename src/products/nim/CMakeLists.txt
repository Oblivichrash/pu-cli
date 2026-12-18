add_library(pu_product_nim STATIC descriptor.cpp)
target_link_libraries(pu_product_nim PUBLIC pu_llm_base)
