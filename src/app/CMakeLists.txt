add_library(pu_app STATIC
    runtime_assembler.cpp
)
target_include_directories(pu_app PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(pu_app PUBLIC pu_runtime)