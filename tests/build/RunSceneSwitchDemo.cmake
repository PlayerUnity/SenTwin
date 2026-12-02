cmake_minimum_required(VERSION 3.25)
foreach(required SOURCE_ROOT BUILD_ROOT DOTNET COMPILER SCRIPT_CORE VALIDATOR)
    if(NOT DEFINED ${required})
        message(FATAL_ERROR "Missing ${required}")
    endif()
endforeach()
string(RANDOM LENGTH 8 ALPHABET 0123456789abcdef token)
file(REAL_PATH "${BUILD_ROOT}/.." parent_build)
set(root "${parent_build}/scene-${token}")
set(project "${root}/Project")
file(MAKE_DIRECTORY "${project}")
foreach(item Assets ProjectSettings SceneSwitch.project)
    file(COPY "${SOURCE_ROOT}/examples/SceneSwitch/${item}" DESTINATION "${project}")
endforeach()
file(TO_CMAKE_PATH "${SCRIPT_CORE}" SCRIPT_CORE)
file(WRITE "${root}/compile.json" "{
  \"projectUuid\":\"8f21d3a0-7000-4000-8000-000000009001\",
  \"projectRoot\":\"${project}\",
  \"sources\":[{\"assetUuid\":\"8f21d3a0-7000-4000-8000-00000000c001\",\"path\":\"${project}/Assets/Scripts/SceneSwitchPage.cs\"}],
  \"scriptCoreAssemblyPath\":\"${SCRIPT_CORE}\",\"outputDirectory\":\"${project}/Library/ScriptAssemblies\",
  \"requestGeneration\":1,\"buildConfiguration\":\"Debug\"
}")
execute_process(COMMAND "${DOTNET}" "${COMPILER}" "${root}/compile.json"
    RESULT_VARIABLE compiled OUTPUT_VARIABLE compiler_output ERROR_VARIABLE compiler_error TIMEOUT 60)
file(WRITE "${root}/compiler-result.json" "${compiler_output}\n${compiler_error}")
if(NOT compiled EQUAL 0)
    message(FATAL_ERROR "SceneSwitch project compilation failed: ${compiler_output} ${compiler_error}; evidence=${root}")
endif()
execute_process(COMMAND "${VALIDATOR}" "${SOURCE_ROOT}" "${project}/SceneSwitch.project" "${root}/Player" --publish-only
    RESULT_VARIABLE published OUTPUT_VARIABLE publication_output ERROR_VARIABLE publication_error TIMEOUT 120)
file(WRITE "${root}/publication.txt" "${publication_output}\n${publication_error}")
if(NOT published EQUAL 0)
    message(FATAL_ERROR "SceneSwitch formal publication failed: ${publication_output} ${publication_error}; evidence=${root}")
endif()
# Only this test's isolated author copy is hidden. The example source project is untouched.
file(RENAME "${project}" "${root}/AuthorHidden")
file(MAKE_DIRECTORY "${root}/Relocated")
file(RENAME "${root}/Player" "${root}/Relocated/Player")
set(package "${root}/Relocated/Player")
# Fault injection mutates only a disposable package copy. The delivered package
# is exercised independently with byte/path/mtime fingerprints before/after.
file(COPY "${package}" DESTINATION "${root}/FaultProbe")
execute_process(COMMAND "${VALIDATOR}" --runtime-only "${root}/FaultProbe/Player"
    WORKING_DIRECTORY "${root}/Relocated"
    RESULT_VARIABLE verified OUTPUT_VARIABLE validation_output ERROR_VARIABLE validation_error TIMEOUT 120)
file(WRITE "${root}/validation.txt" "${validation_output}\n${validation_error}")
if(NOT verified EQUAL 0)
    message(FATAL_ERROR "SceneSwitch native/managed regression failed: ${validation_output} ${validation_error}; evidence=${root}")
endif()
execute_process(COMMAND "${VALIDATOR}" --readonly-runtime "${package}"
    WORKING_DIRECTORY "${root}/Relocated"
    RESULT_VARIABLE readonly_result OUTPUT_VARIABLE readonly_output ERROR_VARIABLE readonly_error TIMEOUT 120)
file(WRITE "${root}/readonly-validation.txt" "${readonly_output}\n${readonly_error}")
if(NOT readonly_result EQUAL 0)
    message(FATAL_ERROR "SceneSwitch read-only package regression failed: ${readonly_output} ${readonly_error}; evidence=${root}")
endif()
file(WRITE "${BUILD_ROOT}/scene-switch-demo-latest.txt" "${package}\n")
message(STATUS "${validation_output}")
message(STATUS "SceneSwitch formal package and evidence: ${package}")
