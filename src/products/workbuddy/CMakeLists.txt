add_library(pu_product_workbuddy STATIC
    descriptor.cpp
    catalog.cpp
    payload.cpp
)
target_link_libraries(pu_product_workbuddy PUBLIC pu_llm_base)
