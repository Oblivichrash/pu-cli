add_library(pu_core STATIC
    beast_http_client.cpp
    config_error.cpp
    error.cpp
    logging.cpp
    platform.cpp
    process.cpp
    retry.cpp
    sse_parser.cpp
    upstream_failure.cpp
    workspace_path.cpp
    # Paging is a leaf utility every module reads; it owns nothing above core.
    ../paging/paging.cpp
)
target_link_libraries(pu_core PUBLIC
    spdlog::spdlog
    Boost::json
    Boost::headers
    OpenSSL::SSL
    OpenSSL::Crypto
)
if(WIN32)
    target_link_libraries(pu_core PRIVATE crypt32)
endif()
