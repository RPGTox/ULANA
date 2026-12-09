# Audit: no Windows API or type in the OS-free code (src/core, src/ui).
# Run: cmake -DULANA_SOURCE_DIR=<repo> -P tools/check_platform_leaks.cmake
# Registered as a CTest test (tests/CMakeLists.txt), so it runs on Windows and on Linux.
# A CMake script instead of .ps1/.sh: one implementation for both platforms.

if(NOT ULANA_SOURCE_DIR)
  get_filename_component(ULANA_SOURCE_DIR "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
endif()

set(_patterns
  "#[ \t]*include[ \t]*<windows\\.h>"
  "#[ \t]*include[ \t]*<(winuser|shellapi|dwmapi|d3d11|dxgi|dcomp)[^>]*>"
  "#[ \t]*include[ \t]*<(winsock2|ws2tcpip|sys/socket|netinet/in|arpa/inet|sys/inotify)[^>]*>"
  "[^A-Za-z0-9_]HWND[^A-Za-z0-9_]"
  "[^A-Za-z0-9_]HANDLE[^A-Za-z0-9_]"
  "[^A-Za-z0-9_]DWORD[^A-Za-z0-9_]"
  "[^A-Za-z0-9_]WCHAR[^A-Za-z0-9_]"
  "[^A-Za-z0-9_]wchar_t[^A-Za-z0-9_]"
  "[^A-Za-z0-9_\"]L\"[^\"]*\""
  "[^A-Za-z0-9_]_WIN32[^A-Za-z0-9_]")

file(GLOB_RECURSE _files
  "${ULANA_SOURCE_DIR}/src/core/*.cpp" "${ULANA_SOURCE_DIR}/src/core/*.hpp"
  "${ULANA_SOURCE_DIR}/src/ui/*.cpp" "${ULANA_SOURCE_DIR}/src/ui/*.hpp"
  "${ULANA_SOURCE_DIR}/src/engines/*.cpp" "${ULANA_SOURCE_DIR}/src/engines/*.hpp")

# ulana_core never includes an engine library header (nor libcurl); only src/engines does.
set(_engine_header_pattern "#[ 	]*include[ 	]*[<\"](onnxruntime[^>\"]*|pocket_tts\.h|qwen3tts_c_api\.h|qwen3_tts\.h|ggml[^>\"]*|whisper\.h|espeak-ng/[^>\"]*|miniaudio\.h|curl/[^>\"]*)[>\"]")
file(GLOB_RECURSE _core_files "${ULANA_SOURCE_DIR}/src/core/*.cpp" "${ULANA_SOURCE_DIR}/src/core/*.hpp")

set(_leaks 0)
foreach(_f IN LISTS _files)
  file(STRINGS "${_f}" _lines)
  set(_n 0)
  foreach(_line IN LISTS _lines)
    math(EXPR _n "${_n} + 1")
    string(REGEX REPLACE "//.*$" "" _code "${_line}")  # comments may name Windows things
    foreach(_p IN LISTS _patterns)
      if(" ${_code} " MATCHES "${_p}")
        file(RELATIVE_PATH _rel "${ULANA_SOURCE_DIR}" "${_f}")
        message(STATUS "LEAK ${_rel}:${_n}: ${_line}")
        math(EXPR _leaks "${_leaks} + 1")
        break()
      endif()
    endforeach()
  endforeach()
endforeach()

foreach(_f IN LISTS _core_files)
  file(STRINGS "${_f}" _lines)
  set(_n 0)
  foreach(_line IN LISTS _lines)
    math(EXPR _n "${_n} + 1")
    if("${_line}" MATCHES "${_engine_header_pattern}")
      file(RELATIVE_PATH _rel "${ULANA_SOURCE_DIR}" "${_f}")
      message(STATUS "ENGINE HEADER IN CORE ${_rel}:${_n}: ${_line}")
      math(EXPR _leaks "${_leaks} + 1")
    endif()
  endforeach()
endforeach()

# The profile archive code reads and writes only through IFileSystem: no stdio
# or stream file access, no miniz file API (miniz is built with MINIZ_NO_STDIO; this catches a later change).
set(_archive_io_pattern "(fopen|std::ofstream|std::ifstream|std::fstream|mz_zip_reader_init_file|mz_zip_writer_init_file|mz_zip_add_mem_to_archive_file)")
file(GLOB _archive_files "${ULANA_SOURCE_DIR}/src/core/games/zip_io.*" "${ULANA_SOURCE_DIR}/src/core/games/profile_archive.*" "${ULANA_SOURCE_DIR}/src/core/games/profile_export.*"
     "${ULANA_SOURCE_DIR}/src/core/games/profile_import.*")
foreach(_f IN LISTS _archive_files)
  file(STRINGS "${_f}" _lines)
  set(_n 0)
  foreach(_line IN LISTS _lines)
    math(EXPR _n "${_n} + 1")
    string(REGEX REPLACE "//.*$" "" _code "${_line}")
    if("${_code}" MATCHES "${_archive_io_pattern}")
      file(RELATIVE_PATH _rel "${ULANA_SOURCE_DIR}" "${_f}")
      message(STATUS "FILE ACCESS OUTSIDE IFileSystem ${_rel}:${_n}: ${_line}")
      math(EXPR _leaks "${_leaks} + 1")
    endif()
  endforeach()
endforeach()

list(LENGTH _files _count)
if(_leaks GREATER 0)
  message(FATAL_ERROR "${_leaks} Windows API/type use(s) in OS-free code or engine header(s) in src/core.")
endif()
message(STATUS "Platform leak check: ${_count} files in src/core, src/ui and src/engines, no Windows API or type; no engine header in src/core.")
