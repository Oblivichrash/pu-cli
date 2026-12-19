add_library(pu_tools STATIC
    ask_dir_tool.cpp
    bash.cpp
    policy.cpp
    read_file.cpp
    paging.cpp
    toolbox.cpp
    write_file.cpp
)
target_link_libraries(pu_tools PUBLIC pu_session)
