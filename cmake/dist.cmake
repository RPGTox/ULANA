# Runtime files of the engines: ONNX Runtime, the GGML backends, espeak-ng data
# and, for development, a link to the repository's models/ folder. The models are gigabytes: they
# are linked (NTFS junction, no admin rights), never copied. Release packaging copies the
# shipped models instead.

# Copies the engine runtime into <dir> after <target> is built.
function(ulana_add_engine_runtime target dir)
  if(NOT ULANA_WITH_ENGINES)
    return()
  endif()
  set(_libs ggml ggml-base)
  foreach(_t IN ITEMS ggml-vulkan ggml-cpu-x64 ggml-cpu-sse42 ggml-cpu-sandybridge ggml-cpu-ivybridge
                      ggml-cpu-piledriver ggml-cpu-haswell ggml-cpu-skylakex ggml-cpu-cannonlake
                      ggml-cpu-cascadelake ggml-cpu-icelake ggml-cpu-cooperlake ggml-cpu-zen4
                      ggml-cpu-alderlake ggml-cpu-sapphirerapids)
    if(TARGET ${_t})
      list(APPEND _libs ${_t})
    endif()
  endforeach()
  set(_cmds COMMAND ${CMAKE_COMMAND} -E make_directory "${dir}"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${ULANA_ORT_DLL}" "${dir}")
  foreach(_t IN LISTS _libs)
    add_dependencies(${target} ${_t})
    list(APPEND _cmds COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:${_t}>" "${dir}")
  endforeach()
  if(TARGET data)
    add_dependencies(${target} data)  # espeak-ng's data compilation
  endif()
  if(ULANA_WITH_POCKETSPHINX)
    # The English aligner data, from the pinned PocketSphinx archive (acoustic
    # model + dictionary, no language models) and ULANA's own assets/aligner/en (aligner.json, maps).
    list(APPEND _cmds
      COMMAND ${CMAKE_COMMAND} -E copy_directory "${ULANA_POCKETSPHINX_MODEL_DIR}/en-us" "${dir}/aligner/en/acoustic"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${ULANA_POCKETSPHINX_MODEL_DIR}/cmudict-en-us.dict"
              "${dir}/aligner/en/dict.dict"
      COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/assets/aligner/en" "${dir}/aligner/en"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${ULANA_POCKETSPHINX_MODEL_DIR}/../../LICENSE"
              "${dir}/aligner/LICENSE-pocketsphinx.txt")
  endif()
  add_custom_command(TARGET ${target} POST_BUILD ${_cmds}
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${ULANA_ESPEAK_DATA_DIR}" "${dir}/espeak-ng-data"
    COMMAND ${CMAKE_COMMAND} -DLINK=${dir}/models -DTARGET_DIR=${CMAKE_SOURCE_DIR}/models
            -P ${CMAKE_SOURCE_DIR}/cmake/link_models.cmake
    VERBATIM)
endfunction()
