add_subdirectory(ollama)
add_subdirectory(openai)
add_subdirectory(deepseek)
add_subdirectory(nim)
add_subdirectory(workbuddy)
add_subdirectory(llamacpp)
add_subdirectory(anthropic)

add_library(pu_product_registry STATIC registry.cpp)
target_link_libraries(pu_product_registry PUBLIC
    pu_product_ollama
    pu_product_openai
    pu_product_deepseek
    pu_product_nim
    pu_product_workbuddy
    pu_product_llamacpp
    pu_product_anthropic
    pu_llm_base
)
