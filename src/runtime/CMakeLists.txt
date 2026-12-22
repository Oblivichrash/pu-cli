add_library(pu_runtime STATIC
    answer.cpp
    command_router.cpp
    executor.cpp
    runtime.cpp
)
target_include_directories(pu_runtime PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(pu_runtime PUBLIC pu_tools pu_mcp)
