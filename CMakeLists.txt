cmake_minimum_required(VERSION 3.21)
project(CrossRemoteControl VERSION 1.0.0 LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

include(GNUInstallDirs)

if(MSVC)
    add_compile_options(/MP)
    add_compile_options(/wd4819)
    add_compile_options(/wd4834)
    add_link_options(/IGNORE:4098)
endif()

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/output")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/output")

# ---- Pre-built dependencies ----
set(DEPS_ROOT "${CMAKE_SOURCE_DIR}/deps" CACHE PATH "Root directory for pre-built dependencies")
message(STATUS "Using pre-built dependencies from: ${DEPS_ROOT}")
include(deps/deps.cmake)

# Set default install prefix to output/package (only if user hasn't overridden it)
if(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
    set(CMAKE_INSTALL_PREFIX "${CMAKE_SOURCE_DIR}/output/package" CACHE PATH "Default install directory" FORCE)
endif()

add_subdirectory(core-sdk)
add_subdirectory(desktop-client)

# ---- Install license files alongside binaries ----
install(FILES
    "${CMAKE_SOURCE_DIR}/LICENSE"
    "${CMAKE_SOURCE_DIR}/NOTICE"
    DESTINATION .
)

install(DIRECTORY "${CMAKE_SOURCE_DIR}/licenses/"
    DESTINATION licenses
    FILES_MATCHING PATTERN "*.txt"
)
