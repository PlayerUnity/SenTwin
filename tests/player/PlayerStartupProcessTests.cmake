# No GPU/window is launched here. The copied executable has no native DLLs.
set(TEST_ROOT "${TEST_ROOT}/中文 Player 包")
file(MAKE_DIRECTORY "${TEST_ROOT}")
file(COPY "${PLAYER}" DESTINATION "${TEST_ROOT}")
get_filename_component(PLAYER_ROOT "${PLAYER}" DIRECTORY)
execute_process(COMMAND "${TEST_ROOT}/SenTwinPlayer.exe" --help
    WORKING_DIRECTORY "${PLAYER_ROOT}" RESULT_VARIABLE RESULT OUTPUT_VARIABLE OUTPUT ERROR_VARIABLE ERROR TIMEOUT 5)
if(NOT RESULT EQUAL 0 OR NOT OUTPUT MATCHES "SenTwinPlayer.*Windows x64")
    message(FATAL_ERROR "Help required bundled DLLs or failed: ${RESULT} ${OUTPUT} ${ERROR}")
endif()
execute_process(COMMAND "${TEST_ROOT}/SenTwinPlayer.exe"
    WORKING_DIRECTORY "${PLAYER_ROOT}" RESULT_VARIABLE RESULT OUTPUT_VARIABLE OUTPUT ERROR_VARIABLE ERROR TIMEOUT 5)
if(NOT RESULT EQUAL 4 OR NOT ERROR MATCHES "ManifestMissing")
    message(FATAL_ERROR "Missing manifest used CWD fallback or failed before diagnostics: ${RESULT} ${OUTPUT} ${ERROR}")
endif()
file(COPY "${PLAYER_ROOT}/PlayerManifest.json" "${PLAYER_ROOT}/Data" DESTINATION "${TEST_ROOT}")
execute_process(COMMAND "${TEST_ROOT}/SenTwinPlayer.exe"
    WORKING_DIRECTORY "${PLAYER_ROOT}" RESULT_VARIABLE RESULT OUTPUT_VARIABLE OUTPUT ERROR_VARIABLE ERROR TIMEOUT 5)
if(NOT RESULT EQUAL 9 OR NOT ERROR MATCHES "DependencyMissing")
    message(FATAL_ERROR "Missing native dependency failed before diagnostics: ${RESULT} ${OUTPUT} ${ERROR}")
endif()
# Keep the test repeatable without deleting a broad build directory.
file(REMOVE "${TEST_ROOT}/PlayerManifest.json")
