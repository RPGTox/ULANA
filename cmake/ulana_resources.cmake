# Windows resources of ULANA.exe: manifest (Per-Monitor-V2 DPI, long paths,
# UTF-8 code page, Common Controls v6), version info, tray icons. Compiled by llvm-windres.
set(_res ${CMAKE_SOURCE_DIR}/src/app/resources/win32)
configure_file(${_res}/app.rc.in ${CMAKE_CURRENT_BINARY_DIR}/app.rc @ONLY)
set(ULANA_WIN32_RC ${CMAKE_CURRENT_BINARY_DIR}/app.rc)
set_source_files_properties(${ULANA_WIN32_RC} PROPERTIES
  OBJECT_DEPENDS "${_res}/ULANA.manifest;${_res}/idle.ico;${_res}/connected.ico;${_res}/conversation.ico;${_res}/error.ico")
