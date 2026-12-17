add_subdirectory(ollama)
add_subdirectory(openai)
add_subdirectory(deepseek)
add_subdirectory(nvidia)
add_subdirectory(tencent)
add_subdirectory(llamacpp)
add_subdirectory(anthropic)

add_library(pu_product_registry STATIC registry.cpp)
target_link_libraries(pu_product_registry PUBLIC
    pu_product_ollama
    pu_product_openai
    pu_product_deepseek
    pu_product_nvidia
    pu_product_tencent
    pu_product_llamacpp
    pu_product_anthropic
    pu_llm_base
)
