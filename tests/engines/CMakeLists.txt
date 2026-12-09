# Engine tests (CTest label "engines"): the real engines with the real models in <repo>/models.
# A test whose model is missing is skipped, not failed. Windows only for now.
file(GLOB ULANA_ENGINE_TEST_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
add_executable(ulana_engine_tests ${ULANA_ENGINE_TEST_SOURCES})
# The fake game's client plays the game in the protocol performance tests.
target_sources(ulana_engine_tests PRIVATE ${CMAKE_SOURCE_DIR}/tools/fake_game/game_client.cpp)
target_include_directories(ulana_engine_tests PRIVATE ${CMAKE_SOURCE_DIR}/tools/fake_game)
target_link_libraries(ulana_engine_tests PRIVATE ulana_engines ulana_core pocket_tts_static Catch2::Catch2WithMain)
# The LLM client tests run a local stub HTTP server (stub_http_server.hpp).
target_link_libraries(ulana_engine_tests PRIVATE nlohmann_json)
if(WIN32)
  target_link_libraries(ulana_engine_tests PRIVATE ws2_32 ulana_platform_win32)  # WinNetwork (loopback socket tests)
endif()
target_compile_options(ulana_engine_tests PRIVATE ${ULANA_WARNINGS})
target_compile_definitions(ulana_engine_tests PRIVATE
  ULANA_TEST_DATA_DIR="${CMAKE_SOURCE_DIR}/tests/data"
  ULANA_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
  ULANA_ENGINE_TEST_BIN_DIR="$<TARGET_FILE_DIR:ulana_engine_tests>")
ulana_add_engine_runtime(ulana_engine_tests $<TARGET_FILE_DIR:ulana_engine_tests>)
catch_discover_tests(ulana_engine_tests
  WORKING_DIRECTORY ${ULANA_TEST_TMP}
  DISCOVERY_MODE PRE_TEST
  PROPERTIES LABELS engines SKIP_RETURN_CODE 4)
