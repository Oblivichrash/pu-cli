add_library(pu_vendor_tencent STATIC
    descriptor.cpp
    catalog.cpp
    payload.cpp
    reasoning.cpp
)
target_link_libraries(pu_vendor_tencent PUBLIC pu_llm_base)
