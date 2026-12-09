# ULANA C/C++ SDK (MIT). Built by ULANA's build for its tests; a mod can also add this folder to its own build.
# SPDX-License-Identifier: MIT
# Copyright (c) ULANA SDK contributors
#
# Standalone:  cmake -S sdk/cpp -B <build> [-DULANA_SDK_TESTS=ON]
# In a build:  add_subdirectory(<path>/sdk/cpp) then target_link_libraries(<mod> PRIVATE ulana_sdk)
cmake_minimum_required(VERSION 3.16)

project(ulana_sdk VERSION 1.0.0 DESCRIPTION "ULANA game mod SDK (C API, C++17)" LANGUAGES CXX)

option(ULANA_SDK_TESTS "Build the SDK tests (ulana_sdk_tests, against a fake ULANA)" OFF)

find_package(Threads REQUIRED)

add_library(ulana_sdk STATIC
  include/ulana.h
  include/ulana_ls.h
  src/internal.hpp
  src/ls_reader.cpp
  src/envelope.cpp
  src/websocket_client.cpp
  src/file_bridge.cpp
  src/client.cpp)
target_include_directories(ulana_sdk
  PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_features(ulana_sdk PUBLIC cxx_std_17)
set_target_properties(ulana_sdk PROPERTIES CXX_EXTENSIONS OFF POSITION_INDEPENDENT_CODE ON)
target_link_libraries(ulana_sdk PUBLIC Threads::Threads)
if(WIN32)
  target_link_libraries(ulana_sdk PUBLIC ws2_32)
endif()
# std::filesystem needs libstdc++fs on GCC < 9
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 9)
  target_link_libraries(ulana_sdk PUBLIC stdc++fs)
endif()

if(ULANA_SDK_TESTS)
  enable_testing()
  add_executable(ulana_sdk_tests tests/test_sdk.cpp)
  target_include_directories(ulana_sdk_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_link_libraries(ulana_sdk_tests PRIVATE ulana_sdk)
  add_test(NAME ulana_sdk_tests COMMAND ulana_sdk_tests)
  set_tests_properties(ulana_sdk_tests PROPERTIES TIMEOUT 120)
  # The .ulana.ls reader (phoneme timings) on the published example.
  add_executable(ulana_ls_tests tests/test_ls_reader.cpp)
  target_link_libraries(ulana_ls_tests PRIVATE ulana_sdk)
  target_compile_definitions(ulana_ls_tests PRIVATE
    ULANA_LS_EXAMPLE="${CMAKE_CURRENT_SOURCE_DIR}/../../protocol/lipsync/example.ulana.ls")
  add_test(NAME ulana_ls_tests COMMAND ulana_ls_tests)
endif()

# The smallest mod (examples/minimal_mod.cpp): used by tools/fake_game/mod_conformance.ps1.
option(ULANA_SDK_EXAMPLES "Build the example mod" ON)
if(ULANA_SDK_EXAMPLES)
  add_executable(minimal_mod examples/minimal_mod.cpp)
  target_link_libraries(minimal_mod PRIVATE ulana_sdk)
endif()
