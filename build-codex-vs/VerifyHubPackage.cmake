set(_root "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}")

set(_required
    "Hub/NexusHub.exe"
    "Hub/Resources/fonts/Inter-Regular.otf"
    "Hub/Resources/icons/nexus.ico"
    "README-Windows.txt")
foreach(_file IN LISTS _required)
    if(NOT EXISTS "${_root}/${_file}")
        message(FATAL_ERROR "NexusHub package is incomplete: missing ${_file}")
    endif()
endforeach()

file(GLOB _dlls "${_root}/Hub/*.dll")
if(NOT _dlls)
    message(FATAL_ERROR "NexusHub package contains no runtime DLLs")
endif()

set(_forbidden build _CPack_Packages Library Logs Temp ProjectSettings
    src tests assets/models assets/scenes)
if(CMAKE_INSTALL_COMPONENT STREQUAL "Hub")
    list(APPEND _forbidden Editors Runtime Managed Tools ManagedLicenses.json)
endif()
foreach(_entry IN LISTS _forbidden)
    if(EXISTS "${_root}/${_entry}")
        message(FATAL_ERROR "NexusHub package contains forbidden entry: ${_entry}")
    endif()
endforeach()
if(EXISTS "${_root}/Hub/nethost.dll" OR
   EXISTS "${_root}/Hub/hostfxr.dll")
    message(FATAL_ERROR "NexusHub package must not carry the project script runtime")
endif()
message(STATUS "NexusHub component layout verified: ${_root}")
