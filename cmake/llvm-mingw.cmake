# Toolchain file: LLVM-MinGW (Clang + libc++ + mingw-w64, UCRT, x86_64).
# No MSVC / Visual Studio involved.
#
# LLVM_MINGW_ROOT: cache or environment variable; else the LLVM-MinGW whose bin folder is on the PATH.

set(ULANA_EXPECTED_CLANG_MAJOR 22)

if(NOT LLVM_MINGW_ROOT)
  if(DEFINED ENV{LLVM_MINGW_ROOT})
    set(LLVM_MINGW_ROOT "$ENV{LLVM_MINGW_ROOT}")
  else()
    find_program(_ulana_mingw_clang x86_64-w64-mingw32-clang++ NO_CACHE)
    if(_ulana_mingw_clang)
      cmake_path(GET _ulana_mingw_clang PARENT_PATH _ulana_mingw_bin)
      cmake_path(GET _ulana_mingw_bin PARENT_PATH LLVM_MINGW_ROOT)
    endif()
  endif()
endif()
file(TO_CMAKE_PATH "${LLVM_MINGW_ROOT}" LLVM_MINGW_ROOT)
set(LLVM_MINGW_ROOT "${LLVM_MINGW_ROOT}" CACHE PATH "LLVM-MinGW root folder")

if(NOT EXISTS "${LLVM_MINGW_ROOT}/bin/x86_64-w64-mingw32-clang++.exe")
  message(FATAL_ERROR
    "LLVM-MinGW not found (LLVM_MINGW_ROOT: '${LLVM_MINGW_ROOT}'). Set the LLVM_MINGW_ROOT environment variable "
    "to the folder that contains bin/x86_64-w64-mingw32-clang++.exe, or put its bin folder on the PATH.")
endif()

# Pass the root to try_compile projects too.
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES LLVM_MINGW_ROOT)

set(_bin "${LLVM_MINGW_ROOT}/bin")
set(CMAKE_C_COMPILER   "${_bin}/x86_64-w64-mingw32-clang.exe")
set(CMAKE_CXX_COMPILER "${_bin}/x86_64-w64-mingw32-clang++.exe")
set(CMAKE_RC_COMPILER  "${_bin}/x86_64-w64-mingw32-windres.exe")
set(CMAKE_AR           "${_bin}/llvm-ar.exe"     CACHE FILEPATH "")
set(CMAKE_RANLIB       "${_bin}/llvm-ranlib.exe" CACHE FILEPATH "")
set(CMAKE_DLLTOOL      "${_bin}/llvm-dlltool.exe" CACHE FILEPATH "")
set(CMAKE_OBJDUMP      "${_bin}/llvm-objdump.exe" CACHE FILEPATH "")

# Fail early when Qt's MaintenanceTool replaced the toolchain with another major version.
execute_process(
  COMMAND "${CMAKE_CXX_COMPILER}" --version
  OUTPUT_VARIABLE _clang_version_out
  RESULT_VARIABLE _clang_version_rc)
if(NOT _clang_version_rc EQUAL 0)
  message(FATAL_ERROR "Cannot run ${CMAKE_CXX_COMPILER} --version")
endif()
string(REGEX MATCH "clang version ([0-9]+)\\.[0-9]+\\.[0-9]+" _m "${_clang_version_out}")
if(NOT CMAKE_MATCH_1 STREQUAL "${ULANA_EXPECTED_CLANG_MAJOR}")
  message(FATAL_ERROR
    "Expected Clang ${ULANA_EXPECTED_CLANG_MAJOR}.x from LLVM-MinGW, found '${_m}'. "
    "Update ULANA_EXPECTED_CLANG_MAJOR in cmake/llvm-mingw.cmake on purpose, or point "
    "LLVM_MINGW_ROOT to the pinned copy.")
endif()

# Linker: lld (default in LLVM-MinGW). Link everything statically, except system DLLs and the
# DLLs we ship on purpose (onnxruntime.dll), so the exe needs no redistributable.
set(CMAKE_EXE_LINKER_FLAGS_INIT    "-fuse-ld=lld -static")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "-fuse-ld=lld -static")
# MODULE libraries too (e.g. GGML's dynamically loaded backends, ggml-cpu-*.dll / ggml-vulkan.dll):
# without it they import libc++.dll / libunwind.dll, which are not on the players' PCs.
set(CMAKE_MODULE_LINKER_FLAGS_INIT "-fuse-ld=lld -static")
