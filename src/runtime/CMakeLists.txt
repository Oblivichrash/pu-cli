add_library(pu_runtime STATIC
    answer.cpp
    command_router.cpp
    executor.cpp
    runtime.cpp
)
target_link_libraries(pu_runtime PUBLIC pu_tools pu_mcp)
