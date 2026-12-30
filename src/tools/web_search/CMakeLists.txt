add_library(pu_tool_web_search STATIC
    web_search.cpp
)
target_include_directories(pu_tool_web_search PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(pu_tool_web_search PUBLIC pu_core)
