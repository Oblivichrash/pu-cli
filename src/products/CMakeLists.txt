# One static library per product keeps products isolated from each other at link
# time: a product cannot reach another product's internals. The registry is the
# one target that joins them, and it is explicit -- no static initializer chooses
# which products this build carries or in what order. The product vocabulary's
# implementation compiles here too: its query API is the registry's public face.
add_subdirectory(ollama)
add_subdirectory(openai)
add_subdirectory(deepseek)
add_subdirectory(nim)
add_subdirectory(workbuddy)
add_subdirectory(llamacpp)
add_subdirectory(anthropic)

add_library(pu_product_registry STATIC
    catalogue_cache.cpp
    listing_probe.cpp
    model_listing.cpp
    registry.cpp
    model_binding.cpp
    product.cpp
    profile.cpp
    reasoning.cpp
)
target_include_directories(pu_product_registry PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(pu_product_registry PUBLIC
    pu_product_ollama
    pu_product_openai
    pu_product_deepseek
    pu_product_nim
    pu_product_workbuddy
    pu_product_llamacpp
    pu_product_anthropic
    pu_llm
)
