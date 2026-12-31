add_library(pu_product_workbuddy STATIC
    descriptor.cpp
    catalog.cpp
    payload.cpp
)
target_include_directories(pu_product_workbuddy PRIVATE ${PROJECT_SOURCE_DIR}/src)

target_link_libraries(pu_product_workbuddy PUBLIC pu_core)
