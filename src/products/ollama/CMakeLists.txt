add_library(pu_product_ollama STATIC descriptor.cpp)
target_link_libraries(pu_product_ollama PUBLIC pu_llm)
