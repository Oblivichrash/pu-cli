add_subdirectory(ollama)
add_subdirectory(ollama_cloud)
add_subdirectory(openai)
add_subdirectory(deepseek)
add_subdirectory(nvidia)
add_subdirectory(tencent)
add_subdirectory(llamacpp)
add_subdirectory(anthropic)

add_library(pu_vendor_registry STATIC registry.cpp)
target_link_libraries(pu_vendor_registry PUBLIC
    pu_vendor_ollama
    pu_vendor_ollama_cloud
    pu_vendor_openai
    pu_vendor_deepseek
    pu_vendor_nvidia
    pu_vendor_tencent
    pu_vendor_llamacpp
    pu_vendor_anthropic
    pu_llm_base
)
