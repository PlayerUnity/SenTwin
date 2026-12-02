# Native Linux distribution. GPU drivers, glibc, X11/Wayland and GL/Vulkan
# loaders remain system dependencies; compiler and application libraries travel
# with each component. Executables use installation-relative RPATHs.
install(FILES
    "${CMAKE_SOURCE_DIR}/assets/hub/fonts/SourceHanSansSC-Medium.otf"
    "${CMAKE_SOURCE_DIR}/assets/hub/fonts/SourceHanSans-OFL.txt"
    DESTINATION "Editors/${PROJECT_VERSION}/assets/editor/fonts" COMPONENT Editor)
set(_sentwin_hub_native_licenses glfw3 imgui spdlog fmt minizip zlib)
set(_sentwin_editor_native_licenses ${_sentwin_hub_native_licenses}
    imguizmo assimp meshoptimizer joltphysics stb utfcpp polyclipping
    jhasse-poly2tri kubazip pugixml rapidjson vulkan-loader vulkan-headers)
foreach(_component Hub Editor)
    if(_component STREQUAL "Hub")
        set(_destination Hub)
        set(_ports ${_sentwin_hub_native_licenses})
    else()
        set(_destination "Editors/${PROJECT_VERSION}")
        set(_ports ${_sentwin_editor_native_licenses})
    endif()
    foreach(_port IN LISTS _ports)
        set(_notice "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/${_port}/copyright")
        if(EXISTS "${_notice}")
            install(FILES "${_notice}" DESTINATION "${_destination}/Licenses/Native"
                RENAME "${_port}.txt" COMPONENT ${_component})
        endif()
    endforeach()
    if(EXISTS "/usr/share/doc/libssl1.1/copyright")
        install(FILES "/usr/share/doc/libssl1.1/copyright"
            DESTINATION "${_destination}/Licenses/Native" RENAME OpenSSL.txt COMPONENT ${_component})
    elseif(EXISTS "/usr/share/doc/libssl3/copyright")
        install(FILES "/usr/share/doc/libssl3/copyright"
            DESTINATION "${_destination}/Licenses/Native" RENAME OpenSSL.txt COMPONENT ${_component})
    endif()
    if(DEFINED ENV{SENTWIN_COMPILER_PREFIX} AND EXISTS "$ENV{SENTWIN_COMPILER_PREFIX}/share/licenses")
        install(DIRECTORY "$ENV{SENTWIN_COMPILER_PREFIX}/share/licenses/"
            DESTINATION "${_destination}/Licenses/Compiler" COMPONENT ${_component})
    endif()
endforeach()
configure_file("${CMAKE_SOURCE_DIR}/cmake/InstallLinuxDependencies.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/InstallLinuxDependencies.cmake" @ONLY)
install(SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/InstallLinuxDependencies.cmake" COMPONENT Hub)
install(SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/InstallLinuxDependencies.cmake" COMPONENT Editor)
configure_file("${CMAKE_SOURCE_DIR}/cmake/VerifyLinuxPackage.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/VerifyLinuxPackage.cmake" @ONLY)
install(SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/VerifyLinuxPackage.cmake" COMPONENT Hub)
install(SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/VerifyLinuxPackage.cmake" COMPONENT Editor)
