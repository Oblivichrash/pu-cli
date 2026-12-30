add_library(pu_session STATIC
    error.cpp
    graph.cpp
    origin.cpp
    request.cpp
    session.cpp
    settings.cpp
    session_store.cpp
    usage.cpp
)
target_include_directories(pu_session PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(pu_session PUBLIC pu_config)
