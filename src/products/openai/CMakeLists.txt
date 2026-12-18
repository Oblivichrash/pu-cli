add_library(pu_product_openai STATIC descriptor.cpp)
target_link_libraries(pu_product_openai PUBLIC pu_llm)
