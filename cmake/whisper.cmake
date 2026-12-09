# whisper.cpp v1.9.1 (MIT) over the shared GGML of cmake/tts_engines.cmake.
# v1.9.1 is the newest release whose vendored GGML is v0.15.1, the version our qwen3-tts.cpp
# submodule carries (ggml.h, ggml-backend.h, ggml-cpu.h, gguf.h identical apart from line endings,
# checked). whisper.cpp's own CMake is not used: it would build a second GGML.
FetchContent_Declare(whisper_cpp
  URL      https://github.com/ggml-org/whisper.cpp/archive/refs/tags/v1.9.1.tar.gz
  URL_HASH SHA256=147267177eef7b22ec3d2476dd514d1b12e160e176230b740e3d1bd600118447
  SOURCE_SUBDIR _no_cmake)
FetchContent_MakeAvailable(whisper_cpp)

add_library(whisper STATIC ${whisper_cpp_SOURCE_DIR}/src/whisper.cpp)
target_include_directories(whisper SYSTEM PUBLIC ${whisper_cpp_SOURCE_DIR}/include)
# M_PI: whisper.cpp's own CMake sets these (MSVC / POSIX); strict C++20 without extensions needs them.
target_compile_definitions(whisper PRIVATE WHISPER_VERSION="1.9.1" _USE_MATH_DEFINES)
if(NOT WIN32)
  target_compile_definitions(whisper PRIVATE _XOPEN_SOURCE=600)
endif()
target_compile_options(whisper PRIVATE -w)  # third-party code: its warnings are not ours
target_compile_features(whisper PRIVATE cxx_std_17)
target_link_libraries(whisper PUBLIC ggml Threads::Threads)
