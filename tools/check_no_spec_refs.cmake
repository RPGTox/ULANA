# ULANA's sources and the documents shipped with them stand alone: they name no specification id
# (requirement, task, contract or research ids), no planning document, no owner and no date.
# Run: cmake -DULANA_SOURCE_DIR=<repo> -P tools/check_no_spec_refs.cmake (registered as a CTest test).
if(NOT ULANA_SOURCE_DIR)
  get_filename_component(ULANA_SOURCE_DIR "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
endif()

set(_globs)
foreach(_dir src tests sdk games protocol tools cmake model_recipes assets)
  foreach(_ext h hpp c cpp lua py ps1 cmake md txt)
    list(APPEND _globs "${ULANA_SOURCE_DIR}/${_dir}/*.${_ext}")
  endforeach()
endforeach()
file(GLOB_RECURSE _files ${_globs})
list(APPEND _files "${ULANA_SOURCE_DIR}/CMakeLists.txt")
# Vendored code keeps its own text.
list(FILTER _files EXCLUDE REGEX "/third_party/")
# This check names what it looks for.
list(FILTER _files EXCLUDE REGEX "/tools/check_(no_spec_refs|sdk_origin)\\.cmake$")

# Ids: FR-012, R-517, SC-011, C-10, T045, US7, "FB 8.4". Dates: 2026-11-23, but not a timestamp
# (2026-11-23T10:00, 2026-11-23 10:00) or a time-stamped file name (2026-11-23_18-03), which are data.
set(_id "(^|[^A-Za-z0-9_])((N?FR|SC|SP|R|C|S|Q)-[0-9][0-9]|T[0-9][0-9][0-9]|US[0-9]+|FB [0-9]+\\.[0-9])([^A-Za-z0-9_]|$)")
set(_who "[Oo]wner [0-9]|[Oo]wner V[0-9]|[Oo]wner decision|[Oo]wner-validated")
set(_date "(^|[^0-9])20[0-9][0-9]-[01][0-9]-[0-3][0-9]([^T0-9 _]|$| [^0-9])")
set(_doc "contracts/|specs/|specifications\\.txt|data-model\\.md|research\\.md|plan\\.md|spec\\.md|fork-behaviour|[Cc]onstitution|Principle [IVX]+|[Ff]eature 0[0-9][0-9]")

set(_bad 0)
foreach(_f IN LISTS _files)
  file(RELATIVE_PATH _rel "${ULANA_SOURCE_DIR}" "${_f}")
  file(STRINGS "${_f}" _lines REGEX "${_id}|${_who}|${_date}|${_doc}")
  if(_lines)
    message(STATUS "SPEC REFERENCE ${_rel}: ${_lines}")
    math(EXPR _bad "${_bad} + 1")
  endif()
endforeach()

list(LENGTH _files _count)
if(_bad GREATER 0)
  message(FATAL_ERROR "${_bad} file(s) name a specification id, a planning document, the owner or a date.")
endif()
message(STATUS "Spec reference check: ${_count} files, none names a specification id, planning document, owner or date.")
