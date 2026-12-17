file(GLOB_RECURSE ULANA_LINUX_SOURCES CONFIGURE_DEPENDS \${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
add_library(ulana_platform_linux STATIC \${ULANA_LINUX_SOURCES})
target_link_libraries(ulana_platform_linux PUBLIC ulana_core ulana_ui imgui_sdl3_opengl3 SDL3::SDL3 OpenGL::GL)
target_compile_options(ulana_platform_linux PRIVATE \${ULANA_WARNINGS})
