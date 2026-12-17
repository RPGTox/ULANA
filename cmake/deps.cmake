# Third-party libraries, each pinned to an exact archive + SHA-256 (no vcpkg).
#
# We define our own small targets instead of using the projects' CMake files, so nothing builds
# examples/tests and nothing installs. SOURCE_SUBDIR points to a folder without CMakeLists.txt,
# which makes FetchContent_MakeAvailable download only.
#
# Core deps (ImGui core, nlohmann/json, spdlog) build on every platform. The ImGui
# Windows backends only on WIN32. Catch2 only with tests. ONNX Runtime, miniaudio and espeak-ng with
# ULANA_WITH_ENGINES; libcurl (the LLM client) too.

include(FetchContent)
set(FETCHCONTENT_QUIET OFF)
# Keep downloads inside the build tree (portability: nothing in user caches).
set(FETCHCONTENT_BASE_DIR "${CMAKE_BINARY_DIR}/_deps" CACHE PATH "" FORCE)

# --- Dear ImGui (docking branch) -- MIT ----------------------------------------------------------
FetchContent_Declare(imgui
  URL      https://github.com/ocornut/imgui/archive/refs/tags/v1.93.0-docking.tar.gz
  URL_HASH SHA256=746c265540bd3aa109570f29492ef4d8f5b421dd9fd0049c35ca35f21496f1a5
  SOURCE_SUBDIR _no_cmake)
FetchContent_MakeAvailable(imgui)

# OS-free ImGui core (used by ulana_ui and the tests on every platform).
add_library(imgui_core STATIC
  ${imgui_SOURCE_DIR}/imgui.cpp
  ${imgui_SOURCE_DIR}/imgui_demo.cpp
  ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp)
target_include_directories(imgui_core SYSTEM PUBLIC ${imgui_SOURCE_DIR})
# imgui.ini must never be written to the working directory: each window sets io.IniFilename = nullptr.
target_compile_definitions(imgui_core PUBLIC IMGUI_DISABLE_OBSOLETE_FUNCTIONS)

if(WIN32)
  add_library(imgui_win32_dx11 STATIC
    ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp)
  target_include_directories(imgui_win32_dx11 SYSTEM PUBLIC ${imgui_SOURCE_DIR}/backends)
  target_compile_definitions(imgui_win32_dx11 PRIVATE ${ULANA_WIN32_DEFINITIONS})
  target_link_libraries(imgui_win32_dx11 PUBLIC imgui_core d3d11 dxgi d3dcompiler dwmapi gdi32 imm32)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND ULANA_BUILD_LINUX_APP)
  find_package(SDL3 CONFIG REQUIRED)
  find_package(OpenGL REQUIRED)
  add_library(imgui_sdl3_opengl3 STATIC
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp)
  target_include_directories(imgui_sdl3_opengl3 SYSTEM PUBLIC ${imgui_SOURCE_DIR}/backends)
  target_link_libraries(imgui_sdl3_opengl3 PUBLIC imgui_core SDL3::SDL3 OpenGL::GL)
endif()

# --- nlohmann/json -- MIT ------------------------------------------------------------------------
FetchContent_Declare(nlohmann_json
  URL      https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
  URL_HASH SHA256=42f6e95cad6ec532fd372391373363b62a14af6d771056dbfc86160e6dfff7aa
  SOURCE_SUBDIR _no_cmake)
FetchContent_MakeAvailable(nlohmann_json)

add_library(nlohmann_json INTERFACE)
target_include_directories(nlohmann_json SYSTEM INTERFACE ${nlohmann_json_SOURCE_DIR}/single_include)

# --- spdlog 1.17.0 -- MIT --------------------------------------------------------
# Compiled library, std::format instead of the bundled fmt (libc++ 22 / libstdc++ 13+). Its file
# sinks are never used: ULANA logs through IFileSystem.
FetchContent_Declare(spdlog
  URL      https://github.com/gabime/spdlog/archive/refs/tags/v1.17.0.tar.gz
  URL_HASH SHA256=d8862955c6d74e5846b3f580b1605d2428b11d97a410d86e2fb13e857cd3a744
  SOURCE_SUBDIR _no_cmake)
FetchContent_MakeAvailable(spdlog)

add_library(spdlog STATIC
  ${spdlog_SOURCE_DIR}/src/spdlog.cpp
  ${spdlog_SOURCE_DIR}/src/stdout_sinks.cpp
  ${spdlog_SOURCE_DIR}/src/async.cpp
  ${spdlog_SOURCE_DIR}/src/cfg.cpp)
target_include_directories(spdlog SYSTEM PUBLIC ${spdlog_SOURCE_DIR}/include)
target_compile_definitions(spdlog PUBLIC SPDLOG_COMPILED_LIB SPDLOG_USE_STD_FORMAT SPDLOG_DISABLE_DEFAULT_LOGGER)
find_package(Threads REQUIRED)
target_link_libraries(spdlog PUBLIC Threads::Threads)

# --- miniz 3.1.2 -- MIT: game profile archives (.zip) ------------------
# Core dependency (OS-free C, builds on every platform). Used on memory buffers only: no stdio, so miniz
# can never open or write a file itself; all file access stays in IFileSystem.
FetchContent_Declare(miniz
  URL      https://github.com/richgel999/miniz/releases/download/3.1.2/miniz-3.1.2.zip
  URL_HASH SHA256=f0446d863f9c19926ad9483c523fdc42e42b8d4a6a431d27e09d49c79a140d9a
  SOURCE_SUBDIR _no_cmake)
FetchContent_MakeAvailable(miniz)

add_library(miniz STATIC ${miniz_SOURCE_DIR}/miniz.c)
target_include_directories(miniz SYSTEM PUBLIC ${miniz_SOURCE_DIR})
target_compile_definitions(miniz PUBLIC MINIZ_NO_STDIO MINIZ_NO_TIME MINIZ_NO_ZLIB_COMPATIBLE_NAMES)
target_compile_options(miniz PRIVATE -w)

# --- Catch2 3.16.1 -- BSL-1.0, tests only ----------------------------------------
if(ULANA_BUILD_TESTS)
  set(CATCH_INSTALL_DOCS OFF CACHE BOOL "" FORCE)
  set(CATCH_INSTALL_EXTRAS OFF CACHE BOOL "" FORCE)
  set(CATCH_BUILD_TESTING OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(Catch2
    URL      https://github.com/catchorg/Catch2/archive/refs/tags/v3.16.1.tar.gz
    URL_HASH SHA256=d16bd1b8b2364918bd472cb216394acb93bde6784890df0d91bccfb3f28d777d
    EXCLUDE_FROM_ALL)
  FetchContent_MakeAvailable(Catch2)
  list(APPEND CMAKE_MODULE_PATH "${catch2_SOURCE_DIR}/extras")

  # --- Lua 5.3.6 -- MIT, tests only: runs the Lua SDK's tests, never shipped ---------
  FetchContent_Declare(lua53
    URL      https://www.lua.org/ftp/lua-5.3.6.tar.gz
    URL_HASH SHA256=fc5fd69bb8736323f026672b1b7235da613d7177e72558893a0bdcd320466d60
    SOURCE_SUBDIR _no_cmake)
  FetchContent_MakeAvailable(lua53)
  file(GLOB _lua_src ${lua53_SOURCE_DIR}/src/*.c)
  list(FILTER _lua_src EXCLUDE REGEX "/(lua|luac)\\.c$")
  add_executable(lua53 ${_lua_src} ${lua53_SOURCE_DIR}/src/lua.c)
  target_compile_options(lua53 PRIVATE -w)
  if(NOT WIN32)
    # LUA_USE_LINUX without LUA_USE_READLINE: the interpreter only runs test scripts, so no
    # readline headers are needed on the build machine.
    target_compile_definitions(lua53 PRIVATE LUA_USE_POSIX LUA_USE_DLOPEN)
    target_link_libraries(lua53 PRIVATE m dl)
  endif()
endif()

# --- json-schema-validator 2.4.1 -- MIT: protocol message schemas (draft-07) -------
# Core dependency, OS-free C++ on nlohmann/json; schemas are loaded through IFileSystem by our own loader.
FetchContent_Declare(json_schema_validator
  URL      https://github.com/pboettch/json-schema-validator/archive/refs/tags/2.4.1.tar.gz
  URL_HASH SHA256=0c8bf7ba59bd50e312d82da4bab1d49cf3e2211cfbd659472f9c90505d2a4e4c
  SOURCE_SUBDIR _no_cmake)
FetchContent_MakeAvailable(json_schema_validator)
add_library(json_schema_validator STATIC
  ${json_schema_validator_SOURCE_DIR}/src/json-schema-draft7.json.cpp
  ${json_schema_validator_SOURCE_DIR}/src/json-uri.cpp
  ${json_schema_validator_SOURCE_DIR}/src/json-validator.cpp
  ${json_schema_validator_SOURCE_DIR}/src/json-patch.cpp
  ${json_schema_validator_SOURCE_DIR}/src/string-format-check.cpp
  ${json_schema_validator_SOURCE_DIR}/src/smtp-address-validator.cpp)
target_include_directories(json_schema_validator SYSTEM PUBLIC ${json_schema_validator_SOURCE_DIR}/src)
target_link_libraries(json_schema_validator PUBLIC nlohmann_json)
target_compile_options(json_schema_validator PRIVATE -w)

# ======== Engine dependencies =====================================================================
# ONNX Runtime, miniaudio and espeak-ng: speaking engines, voice design, audio I/O.
if(ULANA_WITH_ENGINES)

# --- miniaudio -- MIT-0 / public domain -----------------------------------------------------------
FetchContent_Declare(miniaudio
  URL      https://github.com/mackron/miniaudio/archive/refs/tags/0.11.26.tar.gz
  URL_HASH SHA256=838ba55a21c9142adf7b76bdc4351e5cd8b7ae128f46b25ec25f94ae9969c600
  SOURCE_SUBDIR _no_cmake)
FetchContent_MakeAvailable(miniaudio)

add_library(miniaudio STATIC ${miniaudio_SOURCE_DIR}/miniaudio.c)
target_include_directories(miniaudio SYSTEM PUBLIC ${miniaudio_SOURCE_DIR})

# --- ONNX Runtime (official Windows x64 build, C API) -- MIT -------------------------------------
# Source: Microsoft's NuGet package Microsoft.ML.OnnxRuntime (verified owner on nuget.org;
# onnxruntime.dll Authenticode-signed by Microsoft Corporation). The GitHub
# repository microsoft/onnxruntime returned 404 when this was checked, so its release zips were not used.
# The package is a zip; DOWNLOAD_NAME gives it a .zip name so CMake extracts it.
# Built with MSVC, used only through the ABI-stable C API.
FetchContent_Declare(onnxruntime
  URL           https://api.nuget.org/v3-flatcontainer/microsoft.ml.onnxruntime/1.32.0/microsoft.ml.onnxruntime.1.32.0.nupkg
  URL_HASH      SHA256=a9150bc2992cbbb6722070da9910e1ffa989a8bfc67bdd5bb8e745ca755641db
  DOWNLOAD_NAME microsoft.ml.onnxruntime.1.32.0.zip
  SOURCE_SUBDIR _no_cmake)
FetchContent_MakeAvailable(onnxruntime)

add_library(onnxruntime SHARED IMPORTED GLOBAL)
if(WIN32)
  set(ULANA_ORT_DLL "${onnxruntime_SOURCE_DIR}/runtimes/win-x64/native/onnxruntime.dll" CACHE INTERNAL "")
  set_target_properties(onnxruntime PROPERTIES
    IMPORTED_LOCATION "${ULANA_ORT_DLL}"
    IMPORTED_IMPLIB   "${onnxruntime_SOURCE_DIR}/runtimes/win-x64/native/onnxruntime.lib"
    INTERFACE_INCLUDE_DIRECTORIES "${onnxruntime_SOURCE_DIR}/build/native/include")
else()
  # Same pinned package: it also carries the Linux x64 library (linux-engines preset).
  set(ULANA_ORT_DLL "${onnxruntime_SOURCE_DIR}/runtimes/linux-x64/native/libonnxruntime.so" CACHE INTERNAL "")
  set_target_properties(onnxruntime PROPERTIES
    IMPORTED_LOCATION "${ULANA_ORT_DLL}"
    INTERFACE_INCLUDE_DIRECTORIES "${onnxruntime_SOURCE_DIR}/build/native/include")
endif()

# Copies onnxruntime.dll next to an executable after each build.
function(ulana_copy_onnxruntime target)
  add_custom_command(TARGET ${target} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${ULANA_ORT_DLL}" "$<TARGET_FILE_DIR:${target}>"
    VERBATIM)
endfunction()

# --- espeak-ng (text -> phonemes for Kokoro-82M) -- GPL-3.0 (compatible with AGPL-3.0) ----------
# Only the phonemizer is used: no audio output, no MBROLA / sonic / Klatt / speech-player, no
# extra (large) dictionaries. Its data (phoneme tables, dictionaries) is compiled during the build
# into <build>/_deps/espeak_ng-build/espeak-ng-data and shipped next to the exe.
option(ULANA_WITH_ESPEAK "Build espeak-ng (Kokoro voice design)" ON)
if(ULANA_WITH_ESPEAK)
  set(USE_MBROLA OFF CACHE BOOL "" FORCE)
  set(USE_LIBSONIC OFF CACHE BOOL "" FORCE)
  set(USE_LIBPCAUDIO OFF CACHE BOOL "" FORCE)
  set(USE_ASYNC OFF CACHE BOOL "" FORCE)
  set(USE_KLATT OFF CACHE BOOL "" FORCE)
  set(USE_SPEECHPLAYER OFF CACHE BOOL "" FORCE)
  set(ENABLE_TESTS OFF CACHE BOOL "" FORCE)
  set(ESPEAK_BUILD_MANPAGES OFF CACHE BOOL "" FORCE)
  foreach(_d ru zh yue)
    set(EXTRA_${_d} OFF CACHE BOOL "" FORCE)
  endforeach()
  FetchContent_Declare(espeak_ng
    URL      https://github.com/espeak-ng/espeak-ng/archive/refs/tags/1.52.0.tar.gz
    URL_HASH SHA256=bb4338102ff3b49a81423da8a1a158b420124b055b60fa76cfb4b18677130a23
    EXCLUDE_FROM_ALL)
  FetchContent_MakeAvailable(espeak_ng)
  set(ULANA_ESPEAK_DATA_DIR "${espeak_ng_BINARY_DIR}/espeak-ng-data" CACHE INTERNAL "")

  # espeak-ng attaches its include/compat shims (wctype.h, ...) PUBLICLY, which would shadow the
  # system headers in our code. ulana_espeak: only the public headers (copied to a clean folder)
  # and the static libraries by file (espeak-ng + its ucd dependency).
  set(_esp_pub "${CMAKE_BINARY_DIR}/espeak_public/espeak-ng")
  foreach(_h speak_lib.h espeak_ng.h encoding.h)
    configure_file("${espeak_ng_SOURCE_DIR}/src/include/espeak-ng/${_h}" "${_esp_pub}/${_h}" COPYONLY)
  endforeach()
  add_library(ulana_espeak INTERFACE)
  add_dependencies(ulana_espeak espeak-ng ucd)
  target_include_directories(ulana_espeak INTERFACE "${CMAKE_BINARY_DIR}/espeak_public")
  target_compile_definitions(ulana_espeak INTERFACE LIBESPEAK_NG_EXPORT=1)  # static: no dllimport
  target_link_libraries(ulana_espeak INTERFACE "$<TARGET_FILE:espeak-ng>" "$<TARGET_FILE:ucd>")
endif()

# --- PocketSphinx 5.1.1 (forced alignment for .ulana.ls phoneme timings) --------------------------
# CMU BSD-style license (WebRTC VAD BSD-style, jsmn MIT); en-us acoustic model BSD-style (Alpha Cephei,
# model/en-us/en-us/README); CMU Pronouncing Dictionary BSD-style. Our own static target: upstream's
# CMake uses CMAKE_SOURCE_DIR / CMAKE_BINARY_DIR and moves the output folders, so it cannot be a
# subproject. No popen (no helper process, pio.c), no MODELDIR (models are given by path), no programs.
# Its data (en-us acoustic model + dictionary, no language models) is copied to <dist>/aligner/en.
option(ULANA_WITH_POCKETSPHINX "Build PocketSphinx (phoneme timings)" ON)
if(ULANA_WITH_POCKETSPHINX)
  FetchContent_Declare(pocketsphinx
    URL      https://github.com/cmusphinx/pocketsphinx/archive/refs/tags/v5.1.1.tar.gz
    URL_HASH SHA256=e2db414eb66618cd0a98de77507db32517a48f6900b06bfb94c0acc4bef5761d
    SOURCE_SUBDIR _no_cmake)
  FetchContent_MakeAvailable(pocketsphinx)
  set(ULANA_POCKETSPHINX_MODEL_DIR "${pocketsphinx_SOURCE_DIR}/model/en-us" CACHE INTERNAL "")

  include(CheckTypeSize)
  include(CheckIncludeFile)
  check_type_size(long PS_SIZEOF_LONG)
  check_type_size("long long" PS_SIZEOF_LONG_LONG)
  check_include_file(unistd.h PS_HAVE_UNISTD_H)
  set(DEFAULT_RADIX 12)
  set(PS_USE_THREAD_LOCAL_RNG ON)
  set(HAVE_LONG_LONG ${HAVE_PS_SIZEOF_LONG_LONG})
  set(HAVE_SNPRINTF ON)
  set(HAVE_SYS_STAT_H ON)
  set(HAVE_SYS_TYPES_H ON)
  set(HAVE_UNISTD_H ${PS_HAVE_UNISTD_H})
  set(HAVE_INTTYPES_H ON)
  set(HAVE_STDINT_H ON)
  set(SIZEOF_LONG ${PS_SIZEOF_LONG})
  set(SIZEOF_LONG_LONG ${PS_SIZEOF_LONG_LONG})
  set(PACKAGE_NAME PocketSphinx)
  set(PACKAGE_VERSION 5.1.1)
  set(PACKAGE_STRING "PocketSphinx 5.1.1")
  set(PACKAGE_TARNAME pocketsphinx-5.1.1)
  set(PACKAGE_URL https://github.com/cmusphinx/pocketsphinx)
  set(_ps_gen "${CMAKE_BINARY_DIR}/pocketsphinx_gen")
  configure_file("${pocketsphinx_SOURCE_DIR}/config.h.in" "${_ps_gen}/config.h")
  configure_file("${pocketsphinx_SOURCE_DIR}/sphinx_config.h.in" "${_ps_gen}/include/pocketsphinx/sphinx_config.h")

  set(_ps "${pocketsphinx_SOURCE_DIR}/src")
  set(_ps_sources
    acmod.c allphone_search.c bin_mdef.c
    common_audio/vad/vad_gmm.c common_audio/vad/webrtc_vad.c common_audio/vad/vad_filterbank.c
    common_audio/vad/vad_core.c common_audio/vad/vad_sp.c
    common_audio/signal_processing/division_operations.c common_audio/signal_processing/resample_48khz.c
    common_audio/signal_processing/resample.c common_audio/signal_processing/resample_fractional.c
    common_audio/signal_processing/downsample_fast.c common_audio/signal_processing/min_max_operations.c
    common_audio/signal_processing/cross_correlation.c common_audio/signal_processing/vector_scaling_operations.c
    common_audio/signal_processing/resample_by_2_internal.c common_audio/signal_processing/energy.c
    common_audio/signal_processing/spl_inl.c common_audio/signal_processing/get_scaling_square.c
    dict2pid.c dict.c
    fe/fe_sigproc.c fe/fixlog.c fe/fe_warp_inverse_linear.c fe/fe_noise.c fe/fe_warp.c fe/fe_interface.c
    fe/fe_warp_affine.c fe/yin.c fe/fe_warp_piecewise_linear.c
    feat/cmn.c feat/agc.c feat/cmn_live.c feat/feat.c feat/lda.c
    fsg_history.c fsg_lextree.c fsg_search.c hmm.c kws_detections.c kws_search.c
    lm/lm_trie_quant.c lm/ngram_model_trie.c lm/fsg_model.c lm/jsgf.c lm/ngram_model_set.c lm/ngrams_raw.c
    lm/jsgf_scanner.c lm/bitarr.c lm/ngram_model.c lm/lm_trie.c lm/jsgf_parser.c
    mdef.c ms_gauden.c ms_mgau.c ms_senone.c
    ngram_search.c ngram_search_fwdflat.c ngram_search_fwdtree.c phone_loop_search.c
    pocketsphinx.c ps_alignment.c ps_config.c ps_endpointer.c ps_lattice.c ps_mllr.c ps_vad.c
    ptm_mgau.c s2_semi_mgau.c state_align_search.c tmat.c
    util/strfuncs.c util/dtoa.c util/case.c util/filename.c util/slamch.c util/cmd_ln.c util/blas_lite.c
    util/blkarray_list.c util/vector.c util/mmio.c util/hash_table.c util/err.c util/ckd_alloc.c
    util/slapack_lite.c util/matrix.c util/bio.c util/heap.c util/priority_queue.c util/bitvec.c
    util/profile.c util/errno.c util/logmath.c util/glist.c util/f2c_lite.c util/listelem_alloc.c
    util/pio.c util/genrand.c util/soundfiles.c)
  list(TRANSFORM _ps_sources PREPEND "${_ps}/")
  add_library(ulana_pocketsphinx STATIC ${_ps_sources})
  set_target_properties(ulana_pocketsphinx PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
  target_include_directories(ulana_pocketsphinx PRIVATE "${_ps_gen}" "${_ps}")
  target_include_directories(ulana_pocketsphinx SYSTEM PUBLIC
    "${pocketsphinx_SOURCE_DIR}/include" "${_ps_gen}/include")
  target_compile_definitions(ulana_pocketsphinx PRIVATE HAVE_CONFIG_H POCKETSPHINX_EXPORTS SPHINXBASE_EXPORTS
    PS_USE_THREAD_LOCAL_RNG)
  target_compile_options(ulana_pocketsphinx PRIVATE -w)
  if(NOT WIN32)
    target_link_libraries(ulana_pocketsphinx PUBLIC m)
  endif()
endif()


# --- libcurl -- curl license (MIT-style) -- LLM client ---------------------------
# Windows: Schannel = Windows TLS, certificates checked against the Windows certificate store, so the
# SSL-intercepting root of this machine is trusted without disabling verification.
# Linux: OpenSSL (system certificate store). HTTP(S) only, static, no compression / IDN / PSL / SSH /
# HTTP2, no install, no curl.exe, no cookie files.
# Fetched inside a function: BUILD_SHARED_LIBS / BUILD_TESTING must stay local, or GGML (shared
# backends) and CTest registration would inherit them.
function(ulana_fetch_curl)
  set(BUILD_SHARED_LIBS OFF)
  set(BUILD_STATIC_LIBS ON)
  set(BUILD_TESTING OFF)
  set(BUILD_CURL_EXE OFF CACHE BOOL "" FORCE)
  set(BUILD_LIBCURL_DOCS OFF CACHE BOOL "" FORCE)
  set(BUILD_MISC_DOCS OFF CACHE BOOL "" FORCE)
  set(ENABLE_CURL_MANUAL OFF CACHE BOOL "" FORCE)
  set(CURL_DISABLE_INSTALL ON CACHE BOOL "" FORCE)
  foreach(_proto DICT FILE FTP GOPHER IMAP LDAP MQTT POP3 IPFS RTSP SMTP TELNET TFTP WEBSOCKETS)
    set(CURL_DISABLE_${_proto} ON CACHE BOOL "" FORCE)
  endforeach()
  if(WIN32)
    set(CURL_USE_SCHANNEL ON CACHE BOOL "" FORCE)
    set(CURL_USE_OPENSSL OFF CACHE BOOL "" FORCE)
  else()
    # The system's OpenSSL (its certificates); its development files must be installed. Checked here
    # so a missing package gives one clear message instead of curl's configure error.
    find_package(OpenSSL)
    if(NOT OpenSSL_FOUND)
      message(FATAL_ERROR
        "ULANA's LLM client needs the OpenSSL development files on Linux. Install them, then configure again:\n"
        "  Debian / Ubuntu / Mint:  sudo apt install libssl-dev\n"
        "  Fedora / RHEL:           sudo dnf install openssl-devel\n"
        "  Arch:                    sudo pacman -S openssl\n"
        "  openSUSE:                sudo zypper install libopenssl-devel")
    endif()
    set(CURL_USE_OPENSSL ON CACHE BOOL "" FORCE)
  endif()
  set(CURL_USE_LIBPSL OFF CACHE BOOL "" FORCE)
  set(CURL_USE_LIBSSH2 OFF CACHE BOOL "" FORCE)
  set(CURL_USE_LIBSSH OFF CACHE BOOL "" FORCE)
  set(CURL_ZLIB OFF CACHE STRING "" FORCE)
  set(CURL_BROTLI OFF CACHE STRING "" FORCE)
  set(CURL_ZSTD OFF CACHE STRING "" FORCE)
  set(USE_NGHTTP2 OFF CACHE BOOL "" FORCE)
  set(USE_LIBIDN2 OFF CACHE BOOL "" FORCE)
  set(USE_WIN32_IDN OFF CACHE BOOL "" FORCE)
  set(CURL_DISABLE_COOKIES ON CACHE BOOL "" FORCE)
  FetchContent_Declare(curl
    URL      https://curl.se/download/curl-8.23.0.tar.xz
    URL_HASH SHA256=8dadd7d2536a314f982ad05a651b713f426bf7d02cc2c76cffb9796f2218e6c5
    EXCLUDE_FROM_ALL)
  FetchContent_MakeAvailable(curl)
endfunction()
ulana_fetch_curl()

endif()  # engines
