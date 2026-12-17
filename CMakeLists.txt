cmake_minimum_required(VERSION 3.28)

project(ULANA
  VERSION 0.9.0
  DESCRIPTION "ULANA - Universal Local-first AI NPC App"
  LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

option(ULANA_BUILD_TESTS "Build the unit tests (tests/)" OFF)
# linux-core preset: only the OS-free libraries and the tests.
option(ULANA_CORE_ONLY "Build only ulana_core, ulana_ui and the tests (no platform layer, no app)" OFF)
# Real speaking / recognition / audio engines (src/engines). OS-free code with
# heavy dependencies (ONNX Runtime, PocketTTS.cpp, qwen3-tts.cpp + GGML, espeak-ng, whisper.cpp,
# miniaudio); never part of the linux-core check.
option(ULANA_WITH_ENGINES "Build ulana_engines (TTS, voice design, STT, audio devices)" ON)
option(ULANA_BUILD_LINUX_APP "Build the native Linux desktop application" ON)
if(ULANA_CORE_ONLY)
  set(ULANA_WITH_ENGINES OFF CACHE BOOL "" FORCE)
  set(ULANA_BUILD_LINUX_APP OFF CACHE BOOL "" FORCE)
endif()
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
  set(ULANA_BUILD_LINUX_APP OFF CACHE BOOL "" FORCE)
endif()

# Windows API level and Unicode, for Windows-only targets (the platform layer, the app).
# Never global: the core must compile without them.
set(ULANA_WIN32_DEFINITIONS _WIN32_WINNT=0x0A00 WINVER=0x0A00 UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)

# Warnings for ULANA's own targets. Designated initialisers that leave fields to their defaults are
# intended; Clang 19+ warns about them, GCC has no such option (the positive form is tested, since
# compilers accept any unknown -Wno- option silently in a check).
include(CheckCXXCompilerFlag)
check_cxx_compiler_flag(-Wmissing-designated-field-initializers ULANA_HAS_WMISSING_DESIGNATED)
set(ULANA_WARNINGS -Wall -Wextra)
if(ULANA_HAS_WMISSING_DESIGNATED)
  list(APPEND ULANA_WARNINGS -Wno-missing-designated-field-initializers)
endif()

include(cmake/deps.cmake)
if(ULANA_WITH_ENGINES)
  include(cmake/tts_engines.cmake)
  include(cmake/whisper.cmake)
endif()

add_subdirectory(src/core)
set(ULANA_SDK_TESTS ${ULANA_BUILD_TESTS} CACHE BOOL "" FORCE)  # the SDK tests join CTest
add_subdirectory(sdk/cpp)          # The MIT C/C++ SDK (its own licence, sdk/LICENSE)
add_subdirectory(src/ui)
if(ULANA_WITH_ENGINES)
  add_subdirectory(src/engines)
endif()
if(WIN32 AND NOT ULANA_CORE_ONLY)
  add_subdirectory(src/platform/win32)
  add_subdirectory(src/app)
  add_subdirectory(tools/fake_game)  # Fake game / fake ULANA
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND ULANA_BUILD_LINUX_APP)
  if(NOT ULANA_WITH_ENGINES)
    message(FATAL_ERROR "The native Linux desktop application requires ULANA_WITH_ENGINES=ON")
  endif()
  add_subdirectory(src/platform/linux)
  add_subdirectory(src/app/linux)
endif()

if(ULANA_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
