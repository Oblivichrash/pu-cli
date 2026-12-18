add_library(pu_session STATIC
    error.cpp
    graph.cpp
    paging/paging.cpp
    request.cpp
    session.cpp
    settings.cpp
    usage.cpp
)
target_link_libraries(pu_session PUBLIC pu_config)
