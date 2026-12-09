# Unit tests (Catch2 v3), no game and no display needed. Builds on Linux too.
include(Catch)
file(GLOB_RECURSE ULANA_TEST_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/unit/*.cpp)
add_executable(ulana_tests ${ULANA_TEST_SOURCES})
target_link_libraries(ulana_tests PRIVATE ulana_core ulana_ui miniz Catch2::Catch2WithMain)  # miniz: crafted archives
target_compile_options(ulana_tests PRIVATE ${ULANA_WARNINGS})
target_compile_definitions(ulana_tests PRIVATE
  ULANA_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data"
  ULANA_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
set(ULANA_TEST_TMP ${CMAKE_BINARY_DIR}/test_tmp)
file(MAKE_DIRECTORY ${ULANA_TEST_TMP})
catch_discover_tests(ulana_tests WORKING_DIRECTORY ${ULANA_TEST_TMP} DISCOVERY_MODE PRE_TEST)

# No Windows API or type in src/core and src/ui.
add_test(NAME platform_leak_check
         COMMAND ${CMAKE_COMMAND} -DULANA_SOURCE_DIR=${CMAKE_SOURCE_DIR} -P ${CMAKE_SOURCE_DIR}/tools/check_platform_leaks.cmake)
# ULANA's code names no game (games live in their profiles).
add_test(NAME game_neutral_check
         COMMAND ${CMAKE_COMMAND} -DULANA_SOURCE_DIR=${CMAKE_SOURCE_DIR} -P ${CMAKE_SOURCE_DIR}/tools/check_game_neutral.cmake)
# The SDKs are MIT and include no ULANA source.
# The Lua SDK's tests under Lua 5.3, from the repository root.
if(TARGET lua53)
  add_test(NAME sdk_lua_tests COMMAND $<TARGET_FILE:lua53> sdk/lua/tests/test_ulana.lua WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
endif()
add_test(NAME sdk_origin_check
         COMMAND ${CMAKE_COMMAND} -DULANA_SOURCE_DIR=${CMAKE_SOURCE_DIR} -P ${CMAKE_SOURCE_DIR}/tools/check_sdk_origin.cmake)
add_test(NAME spec_reference_check
         COMMAND ${CMAKE_COMMAND} -DULANA_SOURCE_DIR=${CMAKE_SOURCE_DIR} -P ${CMAKE_SOURCE_DIR}/tools/check_no_spec_refs.cmake)

# Engine tests with the real models (label "engines"; skipped when a model is missing).
if(ULANA_WITH_ENGINES)
  include(${CMAKE_SOURCE_DIR}/cmake/dist.cmake)
  add_subdirectory(engines)
  add_subdirectory(${CMAKE_SOURCE_DIR}/tools/lipsync_bench ${CMAKE_BINARY_DIR}/tools/lipsync_bench)
endif()
