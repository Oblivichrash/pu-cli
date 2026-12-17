cmake_minimum_required(VERSION 3.30)
project(pu-cli VERSION 0.7.5 LANGUAGES CXX)

find_package(spdlog REQUIRED)
find_package(Boost 1.83 REQUIRED COMPONENTS json program_options)
find_package(OpenSSL REQUIRED)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    # /bigobj: an object holds at most 65535 sections, and a Debug build of the unit that
    # instantiates Boost.Beast's templates passes that.
    add_compile_definitions(WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
    add_compile_options(/W4 /bigobj)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

include_directories(${PROJECT_SOURCE_DIR}/include ${PROJECT_SOURCE_DIR}/src)

set(PU_GENERATED_INCLUDE_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/cmake/pu_build_config.hpp.in
    ${PU_GENERATED_INCLUDE_DIR}/pu/build_config.hpp
)
include_directories(${PU_GENERATED_INCLUDE_DIR})



add_library(pu_core STATIC
    src/core/beast_http_client.cpp
    src/core/config_error.cpp
    src/core/error.cpp
    src/core/logging.cpp
    src/core/platform.cpp
    src/core/process.cpp
    src/core/retry.cpp
    src/core/sse_parser.cpp
    src/core/upstream_failure.cpp
    src/core/workspace_path.cpp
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

add_library(pu_llm_base STATIC
    src/llm/anthropic_provider.cpp
    src/llm/content.cpp
    src/llm/error.cpp
    src/llm/field_capture.cpp
    src/llm/model_check.cpp
    src/llm/catalogue_cache.cpp
    src/llm/model_factory.cpp
    src/llm/model_listing.cpp
    src/llm/ollama_provider.cpp
    src/llm/openai_protocol.cpp
    src/llm/payload_normalization.cpp
    src/llm/projection.cpp
    src/llm/responses_provider.cpp
    src/llm/streaming_provider.cpp
    src/llm/speech.cpp
    src/llm/transcribe.cpp
    src/llm/model/constraints.cpp
    src/llm/model/model_binding.cpp
    # One file per wire: its reply shape, its probe body, its factories and its catalogue.
    src/llm/protocols/chat_completions.cpp
    src/llm/protocols/messages.cpp
    src/llm/protocols/ollama_native.cpp
    src/llm/protocols/protocol_spec.cpp
    src/llm/protocols/responses.cpp
)
target_link_libraries(pu_llm_base PUBLIC pu_core)

# Every vendor is a descriptor in its own static library. The registry is explicit:
# no static initializer chooses which products this build carries or in what order.
add_library(pu_vendor_ollama STATIC src/vendors/ollama.cpp)
target_link_libraries(pu_vendor_ollama PUBLIC pu_llm_base)

add_library(pu_vendor_ollama_cloud STATIC src/vendors/ollama_cloud.cpp)
target_link_libraries(pu_vendor_ollama_cloud PUBLIC pu_llm_base)

add_library(pu_vendor_openai STATIC src/vendors/openai.cpp)
target_link_libraries(pu_vendor_openai PUBLIC pu_llm_base)

add_library(pu_vendor_deepseek STATIC src/vendors/deepseek.cpp)
target_link_libraries(pu_vendor_deepseek PUBLIC pu_llm_base)

add_library(pu_vendor_nvidia STATIC src/vendors/nvidia.cpp)
target_link_libraries(pu_vendor_nvidia PUBLIC pu_llm_base)

add_library(pu_vendor_tencent STATIC
    src/vendors/tencent.cpp
    src/vendors/tencent_catalog.cpp
    src/vendors/tencent_reasoning.cpp
)
target_link_libraries(pu_vendor_tencent PUBLIC pu_llm_base)

add_library(pu_vendor_llamacpp STATIC src/vendors/llamacpp.cpp)
target_link_libraries(pu_vendor_llamacpp PUBLIC pu_llm_base)

add_library(pu_vendor_anthropic STATIC src/vendors/anthropic.cpp)
target_link_libraries(pu_vendor_anthropic PUBLIC pu_llm_base)

add_library(pu_vendor_registry STATIC src/vendors/registry.cpp)
target_link_libraries(pu_vendor_registry PUBLIC
    pu_vendor_ollama
    pu_vendor_ollama_cloud
    pu_vendor_openai
    pu_vendor_deepseek
    pu_vendor_nvidia
    pu_vendor_tencent
    pu_vendor_llamacpp
    pu_vendor_anthropic
    pu_llm_base
)

# The public llm target still owns the model-facing API, now backed by the registry.
add_library(pu_llm STATIC src/llm/model/vendor.cpp)
target_link_libraries(pu_llm PUBLIC pu_llm_base pu_vendor_registry)

add_library(pu_config STATIC
    src/config/agent_setup.cpp
    src/config/agents.cpp
    src/config/agent_summary.cpp
)
target_link_libraries(pu_config PUBLIC pu_llm)

add_library(pu_session STATIC
    src/session/error.cpp
    src/session/graph.cpp
    src/session/paging/paging.cpp
    src/session/request.cpp
    src/session/session.cpp
    src/session/settings.cpp
    src/session/usage.cpp
)
target_link_libraries(pu_session PUBLIC pu_config)

add_library(pu_mcp STATIC
    src/mcp/client.cpp
    src/mcp/error.cpp
    src/mcp/http_transport.cpp
    src/mcp/stdio_transport.cpp
)
target_link_libraries(pu_mcp PUBLIC pu_config)

add_library(pu_tools STATIC
    src/tools/ask_dir_tool.cpp
    src/tools/bash.cpp
    src/tools/policy.cpp
    src/tools/read_file.cpp
    src/tools/toolbox.cpp
    src/tools/write_file.cpp
)
target_link_libraries(pu_tools PUBLIC pu_session)

add_library(pu_runtime STATIC
    src/runtime/answer.cpp
    src/runtime/command_router.cpp
    src/runtime/executor.cpp
    src/runtime/runtime.cpp
)
target_link_libraries(pu_runtime PUBLIC pu_tools pu_mcp)

add_library(pu_serve STATIC
    src/serve/error.cpp
    src/serve/error_status.cpp
    src/serve/output_frames.cpp
    src/serve/serve_http_routes.cpp
    src/serve/serve_server.cpp
    src/serve/serve_runner.cpp
    src/serve/serve_websocket.cpp
)
target_link_libraries(pu_serve PUBLIC pu_runtime)

add_library(pu_cli STATIC
    src/cli/ask.cpp
    src/cli/cli_agents.cpp
    src/cli/cli_check.cpp
    src/cli/cli.cpp
    src/cli/cli_dispatch.cpp
    src/cli/cli_models.cpp
    src/cli/cli_output.cpp
    src/cli/cli_probe.cpp
    src/cli/cli_setup.cpp
    src/cli/models_command.cpp
    src/cli/probe_command.cpp
    src/cli/sse_command.cpp
)
target_link_libraries(pu_cli PUBLIC
    pu_serve
    Boost::program_options
)

add_executable(pu
    src/main.cpp
)
target_link_libraries(pu PRIVATE pu_cli)

# The page is found relative to the executable, so a build tree without a sibling web/ serves
# nothing.
#
# `POST_BUILD` alone copies only when `pu` is linked, so editing a stylesheet and running the
# build again left the old file being served with every source green -- a page that is not the
# one in the tree, and no build output saying so. The files are listed as inputs of a target of
# their own, so touching one makes the copy run whether or not anything was compiled.
file(GLOB_RECURSE PU_WEB_ASSETS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/web/*)
add_custom_target(pu-web-assets ALL
    COMMAND ${CMAKE_COMMAND} -E rm -rf $<TARGET_FILE_DIR:pu>/web
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${CMAKE_CURRENT_SOURCE_DIR}/web
            $<TARGET_FILE_DIR:pu>/web
    DEPENDS ${PU_WEB_ASSETS}
    COMMENT "Copying web assets beside pu"
    VERBATIM
)
add_dependencies(pu-web-assets pu)

option(BUILD_TESTS "Build unit tests" ON)
if(BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

include(GNUInstallDirs)
install(TARGETS pu RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
if(WIN32)
    # A packaged Windows binary needs its DLLs beside it: spdlog and Boost are on PATH for a
    # build tree, not for a layout that was unzipped.
    install(FILES $<TARGET_RUNTIME_DLLS:pu> DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()
install(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/web/ DESTINATION ${CMAKE_INSTALL_DATADIR}/pu/web)
