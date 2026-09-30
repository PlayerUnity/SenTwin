if(NOT DEFINED NEXUS_CONFIG)
    set(NEXUS_CONFIG Release)
endif()

set(_work "E:/Dev/NexusEngine/build-codex-vs/distribution/${NEXUS_CONFIG}")
set(_install "${_work}/install")
set(_root "${_work}/package")
set(_output "E:/Dev/NexusEngine/build-codex-vs/NexusEditor-0.1.0-windows-x64.zip")
file(REMOVE_RECURSE "${_work}")
file(MAKE_DIRECTORY "${_install}" "${_root}")

execute_process(COMMAND "C:/Program Files/CMake/bin/cmake.exe" --install "E:/Dev/NexusEngine/build-codex-vs"
    --config "${NEXUS_CONFIG}" --component Editor --prefix "${_install}"
    RESULT_VARIABLE _installed)
if(NOT _installed EQUAL 0)
    message(FATAL_ERROR "Cannot stage Nexus Editor distribution")
endif()
set(_source "${_install}/Editors/0.1.0")
file(COPY "${_source}/" DESTINATION "${_root}")

file(GLOB_RECURSE _files RELATIVE "${_root}" "${_root}/*")
list(SORT _files)
set(_entries "")
foreach(_path IN LISTS _files)
    if(IS_DIRECTORY "${_root}/${_path}")
        continue()
    endif()
    file(SIZE "${_root}/${_path}" _size)
    file(SHA256 "${_root}/${_path}" _hash)
    string(REPLACE "\\" "/" _json_path "${_path}")
    if(NOT _entries STREQUAL "")
        string(APPEND _entries ",\n")
    endif()
    string(APPEND _entries
        "    {\"Path\":\"${_json_path}\",\"Size\":${_size},\"Sha256\":\"${_hash}\"}")
endforeach()
file(WRITE "${_root}/PackageManifest.json"
"{\n  \"FormatVersion\": 1,\n  \"EditorVersion\": \"0.1.0\",\n  \"Platform\": \"windows\",\n  \"Architecture\": \"x64\",\n  \"Files\": [\n${_entries}\n  ]\n}\n")

file(REMOVE "${_output}")
execute_process(COMMAND "C:/Program Files/CMake/bin/cmake.exe" -E tar cf "${_output}"
    --format=zip -- . WORKING_DIRECTORY "${_root}" RESULT_VARIABLE _archived)
if(NOT _archived EQUAL 0)
    message(FATAL_ERROR "Cannot create Nexus Editor distribution ZIP")
endif()
message(STATUS "Created ${_output}")
