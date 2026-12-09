# ULANA.exe (Windows entry point; the wiring logic lives in src/core/app, testable with fakes).
include(${CMAKE_SOURCE_DIR}/cmake/ulana_resources.cmake)

add_executable(ULANA WIN32 main_win32.cpp ${ULANA_WIN32_RC})
target_link_libraries(ULANA PRIVATE ulana_platform_win32)
if(ULANA_WITH_ENGINES)
  target_link_libraries(ULANA PRIVATE ulana_engines)
  target_compile_definitions(ULANA PRIVATE ULANA_WITH_ENGINES=1)
endif()
target_compile_options(ULANA PRIVATE -Wall -Wextra)
target_link_options(ULANA PRIVATE -municode -mwindows)

# Runnable portable folder: build/<preset>/dist.
set(ULANA_DIST_DIR ${CMAKE_BINARY_DIR}/dist)
add_custom_command(TARGET ULANA POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E make_directory ${ULANA_DIST_DIR}
  COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:ULANA> ${ULANA_DIST_DIR}
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/fonts ${ULANA_DIST_DIR}/fonts
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/images ${ULANA_DIST_DIR}/images
  # dist/games is rebuilt from games/ (no stale voices from older builds), then checked: no audio.
  COMMAND ${CMAKE_COMMAND} -E rm -rf ${ULANA_DIST_DIR}/games
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/games ${ULANA_DIST_DIR}/games
  COMMAND ${CMAKE_COMMAND} -DULANA_GAMES_DIR=${ULANA_DIST_DIR}/games -P ${CMAKE_SOURCE_DIR}/tools/check_profiles_no_audio.cmake
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/model_recipes ${ULANA_DIST_DIR}/model_recipes
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/protocol/schemas ${ULANA_DIST_DIR}/protocol/schemas
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_SOURCE_DIR}/LICENSE ${CMAKE_SOURCE_DIR}/THIRD_PARTY_LICENSES.md ${ULANA_DIST_DIR}
  VERBATIM)

# Engine runtime next to dist/ULANA.exe: onnxruntime.dll, GGML backends, espeak-ng-data, models link.
include(${CMAKE_SOURCE_DIR}/cmake/dist.cmake)
ulana_add_engine_runtime(ULANA ${ULANA_DIST_DIR})
