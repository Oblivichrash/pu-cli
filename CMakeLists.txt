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

# One CMakeLists per module, beside its sources. Each module's sources are listed
# there by hand; the root only wires the modules together.
add_subdirectory(src/core)
add_subdirectory(src/llm)
add_subdirectory(src/products)
add_subdirectory(src/config)
add_subdirectory(src/session)
add_subdirectory(src/mcp)
add_subdirectory(src/tools)
add_subdirectory(src/runtime)
add_subdirectory(src/serve)
add_subdirectory(src/cli)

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
