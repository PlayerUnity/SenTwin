cmake_minimum_required(VERSION 3.25)
foreach(required SOURCE_ROOT BUILD_ROOT DOTNET COMPILER SCRIPT_CORE VALIDATOR)
    if(NOT DEFINED ${required})
        message(FATAL_ERROR "Missing ${required}")
    endif()
endforeach()
string(TIMESTAMP stamp "%Y%m%d-%H%M%S")
string(RANDOM LENGTH 8 ALPHABET 0123456789abcdef token)
file(REAL_PATH "${BUILD_ROOT}/.." parent_build)
# Windows copy APIs may still enforce MAX_PATH inside the production builder's
# nested transactional staging directories. Keep this isolated fixture short.
set(root "${parent_build}/ui-${token}")
file(MAKE_DIRECTORY "${root}/Project")
foreach(item Assets ProjectSettings MockAccount.project)
    file(COPY "${SOURCE_ROOT}/examples/MockAccount/${item}" DESTINATION "${root}/Project")
endforeach()
set(project "${root}/Project")
file(TO_CMAKE_PATH "${SCRIPT_CORE}" SCRIPT_CORE)
file(WRITE "${root}/compile.json" "{
  \"projectUuid\":\"77b80895-fd95-4dc2-9526-cbf03dc18501\",
  \"projectRoot\":\"${project}\",
  \"sources\":[
    {\"assetUuid\":\"77b80895-fd95-4dc2-9526-cbf03dc15f01\",\"path\":\"${project}/Assets/Scripts/MockAccountFlow.cs\"},
    {\"assetUuid\":\"77b80895-fd95-4dc2-9526-cbf03dc15f02\",\"path\":\"${project}/Assets/Scripts/MockAccountPage.cs\"}],
  \"scriptCoreAssemblyPath\":\"${SCRIPT_CORE}\",
  \"outputDirectory\":\"${project}/Library/ScriptAssemblies\",
  \"requestGeneration\":1,\"buildConfiguration\":\"Debug\"
}")
execute_process(COMMAND "${DOTNET}" "${COMPILER}" "${root}/compile.json"
    RESULT_VARIABLE compiled OUTPUT_VARIABLE compiler_output ERROR_VARIABLE compiler_error TIMEOUT 60)
file(WRITE "${root}/compiler-result.json" "${compiler_output}")
if(NOT compiled EQUAL 0)
    message(FATAL_ERROR "Sample compilation failed: ${compiler_output} ${compiler_error}")
endif()
execute_process(COMMAND "${VALIDATOR}" "${SOURCE_ROOT}" "${project}/MockAccount.project" "${root}/Player"
    RESULT_VARIABLE verified OUTPUT_VARIABLE validation_output ERROR_VARIABLE validation_error TIMEOUT 120)
file(WRITE "${root}/validation.txt" "${validation_output}\n${validation_error}")
if(NOT verified EQUAL 0)
    message(FATAL_ERROR "Sample package/runtime validation failed: ${validation_output} ${validation_error}; evidence=${root}")
endif()
message(STATUS "${validation_output}")
message(STATUS "MockAccount evidence and playable package: ${root}")
if(DEFINED WORLD_UI_VALIDATOR)
    execute_process(COMMAND "${WORLD_UI_VALIDATOR}" --world
        --shader-root "${root}/Player/Data/Shaders" --font-root "${root}/Player/Data/Fonts"
        RESULT_VARIABLE world_ui OUTPUT_VARIABLE world_output ERROR_VARIABLE world_error TIMEOUT 60)
    file(WRITE "${root}/world-ui-validation.txt" "${world_output}\n${world_error}")
    if(NOT world_ui EQUAL 0)
        message(FATAL_ERROR "Published World UI shader/font rendering failed: ${world_ui}; evidence=${root}")
    endif()
    message(STATUS "${world_output}")
endif()
