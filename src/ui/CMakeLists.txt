# ulana_ui: ImGui views only (no renderer, no window, no OS).
file(GLOB_RECURSE ULANA_UI_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
add_library(ulana_ui STATIC ${ULANA_UI_SOURCES})
target_link_libraries(ulana_ui PUBLIC ulana_core imgui_core)
target_compile_options(ulana_ui PRIVATE ${ULANA_WARNINGS})
