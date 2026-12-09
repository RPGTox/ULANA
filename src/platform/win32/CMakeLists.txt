# ulana_platform_win32: the only code allowed to include <windows.h>.
file(GLOB_RECURSE ULANA_WIN32_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
add_library(ulana_platform_win32 STATIC ${ULANA_WIN32_SOURCES})
target_link_libraries(ulana_platform_win32 PUBLIC ulana_core ulana_ui imgui_win32_dx11
  d3d11 dxgi dcomp dwmapi shcore shell32 user32 ole32 advapi32 ws2_32)
target_compile_definitions(ulana_platform_win32 PUBLIC ${ULANA_WIN32_DEFINITIONS})
target_compile_options(ulana_platform_win32 PRIVATE ${ULANA_WARNINGS})
