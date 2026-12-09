# The SDKs under sdk/ are MIT and written from the published contract only.
# Every source file must carry the MIT notice, and none may include ULANA's AGPL sources (src/, core/, ui/...).
# Run: cmake -DULANA_SOURCE_DIR=<repo> -P tools/check_sdk_origin.cmake (registered as a CTest test).
if(NOT ULANA_SOURCE_DIR)
  get_filename_component(ULANA_SOURCE_DIR "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
endif()

file(GLOB_RECURSE _files
  "${ULANA_SOURCE_DIR}/sdk/*.h" "${ULANA_SOURCE_DIR}/sdk/*.hpp" "${ULANA_SOURCE_DIR}/sdk/*.c"
  "${ULANA_SOURCE_DIR}/sdk/*.cpp" "${ULANA_SOURCE_DIR}/sdk/*.lua")
# Third-party code vendored by an SDK keeps its own (MIT) licence header.
list(FILTER _files EXCLUDE REGEX "/third_party/")

set(_bad 0)
foreach(_f IN LISTS _files)
  file(RELATIVE_PATH _rel "${ULANA_SOURCE_DIR}" "${_f}")
  file(READ "${_f}" _text LIMIT 2000)
  if(NOT _text MATCHES "SPDX-License-Identifier: MIT")
    message(STATUS "NO MIT NOTICE ${_rel}")
    math(EXPR _bad "${_bad} + 1")
  endif()
  file(STRINGS "${_f}" _lines REGEX "#[ \t]*include[ \t]*[<\"](core|ui|engines|platform|app)/")
  if(_lines)
    message(STATUS "INCLUDES ULANA SOURCES ${_rel}: ${_lines}")
    math(EXPR _bad "${_bad} + 1")
  endif()
  # The SDK ships inside every game mod: its sources name no owner, no date, no specification id
  # (requirement / task / contract ids) and no path to a document.
  file(STRINGS "${_f}" _lines REGEX
    "(^|[^A-Za-z0-9_])(FR|SC|C|T|R|Q|S)-[0-9][0-9]|[Oo]wner [0-9]|[12][0-9][0-9][0-9]-[01][0-9]-[0-3][0-9]|Copyright \\(c\\) [0-9]|specs/|docs/|[A-Za-z0-9_]\\.md([^A-Za-z0-9_]|$)")
  if(_lines)
    message(STATUS "SPEC ID, OWNER, DATE OR DOCUMENT PATH ${_rel}: ${_lines}")
    math(EXPR _bad "${_bad} + 1")
  endif()
endforeach()

list(LENGTH _files _count)
if(_bad GREATER 0)
  message(FATAL_ERROR "${_bad} SDK file(s) without the MIT notice, including ULANA's AGPL sources, or naming a spec id, owner, date or document path.")
endif()
message(STATUS "SDK origin check: ${_count} files, all MIT, none includes ULANA sources or names a spec id, owner, date or document path.")
