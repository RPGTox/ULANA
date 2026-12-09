# Fake game / fake ULANA test tool. AGPL like ULANA (it uses ULANA's protocol code); the mod
# SDKs it tests are MIT (sdk/).
add_executable(fake_game main.cpp scenario.cpp game_client.cpp fake_ulana.cpp)
target_link_libraries(fake_game PRIVATE ulana_core ulana_platform_win32 ws2_32 ulana_sdk)  # ulana_sdk: .ulana.ls reader
target_include_directories(fake_game PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR})
set_target_properties(fake_game PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/tools)
