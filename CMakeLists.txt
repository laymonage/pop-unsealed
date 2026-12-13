# repop - ReXGlue Recompiled Project
#
# The SDK package provides rexglue_project and the rexglue_setup_* functions.

cmake_minimum_required(VERSION 3.25)
project(repop LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if (REXSDK_DIR)
  add_subdirectory("${REXSDK_DIR}" rexglue-sdk)
else ()
  find_package(rexglue 0.14.0 REQUIRED CONFIG)
endif ()
rexglue_project(repop OUTPUT_DIR generated/default)

# Host sources. src/main.cpp stays on the executable.
set(REPOP_HOST_SOURCES src/repop_hooks.cpp src/serial_trace.cpp src/dlc_boot.cpp src/dlc_entries.cpp)

# OBJECT and never STATIC, an archive drops the REX_EXPORT symbols.
add_library(repop_common OBJECT ${REPOP_HOST_SOURCES})
rexglue_setup_host_library(repop_common)

if (WIN32)
  add_executable(repop WIN32 src/main.cpp)
else ()
  add_executable(repop src/main.cpp)
endif ()

rexglue_setup_target(repop)
target_link_libraries(repop PRIVATE repop_common)
