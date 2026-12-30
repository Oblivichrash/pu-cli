add_library(pu_tools STATIC
    ask_dir_tool.cpp
    builtin_tools.cpp
    bash.cpp
    edit.cpp
    policy.cpp
    read_file.cpp
    paging.cpp
    toolbox.cpp
)
target_include_directories(pu_tools PRIVATE ${PROJECT_SOURCE_DIR}/src)
# Built-in tools live in their own static libraries under tools/<name>/; the
# toolbox's link closure is what makes them available to runtime/.
target_link_libraries(pu_tools PUBLIC
    pu_session
    pu_tool_web_search
    pu_tool_voice
)
