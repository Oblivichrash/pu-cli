add_library(pu_cli STATIC
    ask.cpp
    cli_agents.cpp
    cli_check.cpp
    cli.cpp
    cli_dispatch.cpp
    cli_models.cpp
    cli_output.cpp
    cli_probe.cpp
    cli_setup.cpp
    models_command.cpp
    probe_command.cpp
    sse_command.cpp
)
target_include_directories(pu_cli PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(pu_cli PUBLIC
    pu_serve
    Boost::program_options
)
