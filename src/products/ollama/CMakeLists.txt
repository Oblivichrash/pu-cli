add_library(pu_product_ollama STATIC descriptor.cpp)
target_include_directories(pu_product_ollama PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(pu_product_ollama PUBLIC pu_core)
