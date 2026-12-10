# Stage the PE import closure, not the whole SDK bin directory. DLLs such as
# FreeType and Brotli can be runtime imports of HarfBuzz without being CMake
# link-interface targets. The loader walks those dependencies at startup.
function(inlay_resolve_windows_dlls output runner direct search_dirs)
  set(dirs ${search_dirs})
  foreach(dll IN LISTS direct)
    get_filename_component(dir "${dll}" DIRECTORY)
    list(APPEND dirs "${dir}")
  endforeach()
  list(REMOVE_DUPLICATES dirs)

  # file(GET_RUNTIME_DEPENDENCIES) may return differently-cased absolute
  # Windows paths. Exclude only this host's actual system directory tree.
  file(TO_CMAKE_PATH "$ENV{SystemRoot}" winroot)
  if(NOT IS_ABSOLUTE "${winroot}" OR NOT IS_DIRECTORY "${winroot}/System32")
    message(FATAL_ERROR "Cannot determine Windows system directory")
  endif()
  set(slash [=[[/\\]]=])
  set(system_regex "^")
  string(LENGTH "${winroot}" n)
  math(EXPR last "${n}-1")
  foreach(i RANGE 0 ${last})
    string(SUBSTRING "${winroot}" ${i} 1 c)
    if(c STREQUAL "/")
      string(APPEND system_regex "${slash}")
    elseif(c MATCHES "[A-Za-z]")
      string(TOLOWER "${c}" lower)
      string(TOUPPER "${c}" upper)
      string(APPEND system_regex "[${lower}${upper}]")
    else()
      string(FIND ".^$+*?()[]|\\" "${c}" special)
      if(NOT special EQUAL -1)
        string(APPEND system_regex "\\")
      endif()
      string(APPEND system_regex "${c}")
    endif()
  endforeach()
  if(POLICY CMP0207)
    cmake_policy(SET CMP0207 NEW)
  endif()
  file(GET_RUNTIME_DEPENDENCIES EXECUTABLES "${runner}"
    DIRECTORIES ${dirs}
    RESOLVED_DEPENDENCIES_VAR closure
    PRE_EXCLUDE_REGEXES "^api-ms-.*" "^ext-ms-.*"
    POST_EXCLUDE_REGEXES "${system_regex}${slash}")
  # The MSVC redistributables are supplied explicitly by
  # InstallRequiredSystemLibraries, even when the OS also has copies.
  list(APPEND closure ${direct})
  list(REMOVE_DUPLICATES closure)
  set(${output} "${closure}" PARENT_SCOPE)
endfunction()

function(inlay_stage_windows_dlls runner dest direct search_dirs)
  inlay_resolve_windows_dlls(dlls "${runner}" "${direct}" "${search_dirs}")
  foreach(dll IN LISTS dlls)
    file(COPY "${dll}" DESTINATION "${dest}")
  endforeach()
endfunction()
