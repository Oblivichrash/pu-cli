add_library(pu_runtime STATIC
    command_router.cpp
    executor.cpp
    mcp_tool_registry.cpp
    runtime.cpp
    runtime_bindings.cpp
    runtime_delegate.cpp
    runtime_turn.cpp
)
target_include_directories(pu_runtime PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(pu_runtime PUBLIC pu_tools pu_mcp pu_session)
