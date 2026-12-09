# lipsync_bench: phoneme timing speed and output with the real engines. Test and bench
# builds only (it uses the engine tests' plain file system); never shipped.
add_executable(lipsync_bench main.cpp)
target_link_libraries(lipsync_bench PRIVATE ulana_engines ulana_core)
target_include_directories(lipsync_bench PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/tests/engines)
target_compile_options(lipsync_bench PRIVATE ${ULANA_WARNINGS})
target_compile_definitions(lipsync_bench PRIVATE ULANA_TEST_DATA_DIR="${CMAKE_SOURCE_DIR}/tests/data")
set_target_properties(lipsync_bench PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tools)
ulana_add_engine_runtime(lipsync_bench ${CMAKE_BINARY_DIR}/tools)
