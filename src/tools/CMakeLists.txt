add_library(pu_tools STATIC
    ask_dir_tool.cpp
    bash.cpp
    edit.cpp
    policy.cpp
    read_file.cpp
    paging.cpp
    toolbox.cpp
    voice_tool.cpp
    web_search.cpp
)
target_include_directories(pu_tools PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(pu_tools PUBLIC pu_session)
