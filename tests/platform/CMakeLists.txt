cmake_minimum_required(VERSION 3.24)
project(SenTwinLinuxPlatformTests LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "Run these tests on Linux")
endif()
find_package(OpenSSL REQUIRED COMPONENTS Crypto)
find_package(Threads REQUIRED)
enable_testing()
add_executable(SenTwinLinuxPlatformTests LinuxPlatformTests.cpp
    ../../src/core/HubUserDataContext.cpp ../../src/core/EditorUserDataContext.cpp)
target_include_directories(SenTwinLinuxPlatformTests PRIVATE ../../src)
target_link_libraries(SenTwinLinuxPlatformTests PRIVATE OpenSSL::Crypto Threads::Threads)
add_test(NAME SenTwinLinuxPlatformTests COMMAND SenTwinLinuxPlatformTests)

# Optional process/integration checks after the vcpkg and managed builds.
set(SENTWIN_SCRIPT_COMPILER "" CACHE FILEPATH "Native ScriptCompiler apphost")
set(SENTWIN_SCRIPT_CORE "" CACHE FILEPATH "ScriptCore managed assembly")
set(SENTWIN_TEST_DOTNET_ROOT "" CACHE PATH "Private .NET runtime root")
if(SENTWIN_SCRIPT_COMPILER AND SENTWIN_SCRIPT_CORE)
    find_package(nlohmann_json CONFIG REQUIRED)
    add_executable(SenTwinLinuxScriptCompileTests ../editor/ScriptCompileJobIntegrationTests.cpp
        ../../src/editor/ScriptCompileJob.cpp ../../src/editor/ScriptSourceState.cpp)
    target_include_directories(SenTwinLinuxScriptCompileTests PRIVATE ../../src)
    target_link_libraries(SenTwinLinuxScriptCompileTests PRIVATE OpenSSL::Crypto Threads::Threads nlohmann_json::nlohmann_json)
    target_compile_definitions(SenTwinLinuxScriptCompileTests PRIVATE
        SENTWIN_TEST_SCRIPT_COMPILER="${SENTWIN_SCRIPT_COMPILER}"
        SENTWIN_TEST_SCRIPT_CORE="${SENTWIN_SCRIPT_CORE}"
        SENTWIN_TEST_DOTNET_ROOT="${SENTWIN_TEST_DOTNET_ROOT}")
    add_test(NAME SenTwinLinuxScriptCompileTests COMMAND SenTwinLinuxScriptCompileTests)
    set_tests_properties(SenTwinLinuxScriptCompileTests PROPERTIES TIMEOUT 45)
    add_executable(SenTwinLinuxFakeCompiler LinuxFakeCompiler.cpp)
    add_executable(SenTwinLinuxScriptProcessTests LinuxScriptProcessTests.cpp
        ../../src/editor/ScriptCompileJob.cpp ../../src/editor/ScriptSourceState.cpp)
    target_include_directories(SenTwinLinuxScriptProcessTests PRIVATE ../../src)
    target_link_libraries(SenTwinLinuxScriptProcessTests PRIVATE OpenSSL::Crypto Threads::Threads nlohmann_json::nlohmann_json)
    add_test(NAME SenTwinLinuxScriptProcessTests COMMAND SenTwinLinuxScriptProcessTests $<TARGET_FILE:SenTwinLinuxFakeCompiler>)
    set_tests_properties(SenTwinLinuxScriptProcessTests PROPERTIES TIMEOUT 15)
endif()
