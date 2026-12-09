# Speaking engines: our PocketTTS.cpp fork (default engine) and our
# qwen3-tts.cpp fork + GGML (alternative engine).
# GGML is built once here and shared with whisper.cpp (cmake/whisper.cmake).

set(ULANA_PTT_DIR  "${PROJECT_SOURCE_DIR}/third_party/PocketTTS.cpp")
set(ULANA_QWEN_DIR "${PROJECT_SOURCE_DIR}/third_party/qwen3-tts.cpp")
foreach(_d "${ULANA_PTT_DIR}/CMakeLists.txt" "${ULANA_QWEN_DIR}/CMakeLists.txt" "${ULANA_QWEN_DIR}/ggml/CMakeLists.txt")
  if(NOT EXISTS "${_d}")
    message(FATAL_ERROR "Missing ${_d}: run git submodule update --init --recursive")
  endif()
endforeach()

# --- PocketTTS.cpp (MIT): embedded static library over our `onnxruntime` target, no CLI ----------
set(PTT_BUILD_CLI OFF CACHE BOOL "" FORCE)
set(PTT_BUILD_STATIC_LIB ON CACHE BOOL "" FORCE)
add_subdirectory(${ULANA_PTT_DIR} ${CMAKE_BINARY_DIR}/third_party/pocket_tts EXCLUDE_FROM_ALL)

# --- GGML + qwen3-tts.cpp (MIT) ------------------------------------------------------------------
# The Vulkan SDK (build machines only, tested with 1.4.363.1) is found through the VULKAN_SDK environment
# variable its installer sets; open a new shell after installing it.
find_package(Vulkan QUIET)
option(ULANA_GGML_VULKAN "Build GGML's Vulkan backend (needs the Vulkan SDK on the build machine)" ${Vulkan_FOUND})

set(GGML_NATIVE OFF CACHE BOOL "" FORCE)      # never tune for the build machine (shipped binaries)
set(GGML_OPENMP OFF CACHE BOOL "" FORCE)      # GGML's own thread pool; no libgomp to ship
set(GGML_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GGML_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GGML_CUDA OFF CACHE BOOL "" FORCE)        # needs MSVC on Windows
set(GGML_METAL OFF CACHE BOOL "" FORCE)
set(GGML_VULKAN ${ULANA_GGML_VULKAN} CACHE BOOL "" FORCE)
# The Vulkan shader generator is a separate CMake build (ExternalProject). GGML gives it a toolchain
# file only when cross-compiling; otherwise it expects a compiler on PATH, which a plain shell (not
# Qt Creator) lacks. So the GGML subdirectory sees CMAKE_CROSSCOMPILING (scoped, restored below)
# and gets our LLVM-MinGW toolchain for the generator.
if(CMAKE_TOOLCHAIN_FILE)
  set(GGML_VULKAN_SHADERS_GEN_TOOLCHAIN "${CMAKE_TOOLCHAIN_FILE}" CACHE FILEPATH "" FORCE)
endif()
# Backends as shared libraries loaded at runtime from the root: a PC without a Vulkan
# driver has no Vulkan backend; the best CPU variant is picked at runtime.
set(GGML_BACKEND_DL ON CACHE BOOL "" FORCE)
set(GGML_CPU_ALL_VARIANTS ON CACHE BOOL "" FORCE)

set(QWEN3_TTS_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(QWEN3_TTS_NATIVE OFF CACHE BOOL "" FORCE)
set(QWEN3_TTS_GGML_FROM_SOURCE ON CACHE BOOL "" FORCE)
set(QWEN3_TTS_COREML OFF CACHE BOOL "" FORCE)

# GGML_BACKEND_DL needs shared GGML libraries. BUILD_SHARED_LIBS is set only around this
# add_subdirectory (the qwen3-tts libraries themselves are explicitly STATIC).
set(_ulana_saved_shared ${BUILD_SHARED_LIBS})
set(_ulana_saved_cross ${CMAKE_CROSSCOMPILING})
set(BUILD_SHARED_LIBS ON)
if(GGML_VULKAN_SHADERS_GEN_TOOLCHAIN)
  set(CMAKE_CROSSCOMPILING TRUE)
endif()
add_subdirectory(${ULANA_QWEN_DIR} ${CMAKE_BINARY_DIR}/third_party/qwen3_tts EXCLUDE_FROM_ALL)
set(BUILD_SHARED_LIBS ${_ulana_saved_shared})
set(CMAKE_CROSSCOMPILING ${_ulana_saved_cross})

# Copies the GGML shared libraries (core + every backend variant built) next to `target`.
function(ulana_copy_ggml_dlls target)
  set(_libs ggml ggml-base)
  foreach(_t IN ITEMS ggml-vulkan ggml-cpu-x64 ggml-cpu-sse42 ggml-cpu-sandybridge ggml-cpu-ivybridge
                      ggml-cpu-piledriver ggml-cpu-haswell ggml-cpu-skylakex ggml-cpu-cannonlake
                      ggml-cpu-cascadelake ggml-cpu-icelake ggml-cpu-cooperlake ggml-cpu-zen4
                      ggml-cpu-alderlake ggml-cpu-sapphirerapids)
    if(TARGET ${_t})
      list(APPEND _libs ${_t})
    endif()
  endforeach()
  foreach(_t IN LISTS _libs)
    add_dependencies(${target} ${_t})
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:${_t}>" "$<TARGET_FILE_DIR:${target}>"
      VERBATIM)
  endforeach()
endfunction()
