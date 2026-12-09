# ulana_engines: the real implementations of ITts, IVoiceDesigner, IStt,
# IAudioOutput and IMicCapture. OS-free (no <windows.h>; checked by tools/check_platform_leaks.cmake)
# but linking the heavy engine libraries, so it is not part of the linux-core check.
file(GLOB_RECURSE ULANA_ENGINES_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
add_library(ulana_engines STATIC ${ULANA_ENGINES_SOURCES})
target_link_libraries(ulana_engines PUBLIC ulana_core
  PRIVATE pocket_tts_static qwen3tts_c whisper onnxruntime ulana_espeak miniaudio nlohmann_json CURL::libcurl
          ulana_pocketsphinx)  # Phoneme timings
target_compile_options(ulana_engines PRIVATE ${ULANA_WARNINGS})
