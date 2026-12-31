add_library(pu_core STATIC
    auth.cpp
    beast_http_client.cpp
    cancellation.cpp
    content.cpp
    error.cpp
    provider_error.cpp
    http_client.cpp
    http_error.cpp
    logging.cpp
    platform.cpp
    process.cpp
    retry.cpp
    sse_parser.cpp
    tool_result.cpp
)
target_include_directories(pu_core PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(pu_core PUBLIC
    pu_public_headers
    spdlog::spdlog
    Boost::json
    Boost::headers
    OpenSSL::SSL
    OpenSSL::Crypto
)
if(WIN32)
    target_link_libraries(pu_core PRIVATE crypt32)
endif()
