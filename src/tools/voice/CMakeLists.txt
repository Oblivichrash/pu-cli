add_library(pu_tool_voice STATIC
    voice_tool.cpp
)
target_include_directories(pu_tool_voice PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(pu_tool_voice PUBLIC
    pu_core
    pu_llm
    pu_config
)
