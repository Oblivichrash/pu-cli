add_library(pu_product_tencent STATIC
    descriptor.cpp
    catalog.cpp
    payload.cpp
    reasoning.cpp
)
target_link_libraries(pu_product_tencent PUBLIC pu_llm_base)
