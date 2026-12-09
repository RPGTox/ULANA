# ulana_core: headless, OS-free logic. No OS header here:
# tests/CMakeLists.txt runs tools/check_platform_leaks on this folder.
file(GLOB_RECURSE ULANA_CORE_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
add_library(ulana_core STATIC ${ULANA_CORE_SOURCES})
target_include_directories(ulana_core PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(ulana_core PUBLIC spdlog nlohmann_json PRIVATE miniz json_schema_validator)
target_compile_options(ulana_core PRIVATE ${ULANA_WARNINGS} -Wpedantic)
target_compile_definitions(ulana_core PUBLIC ULANA_VERSION="${PROJECT_VERSION}")
