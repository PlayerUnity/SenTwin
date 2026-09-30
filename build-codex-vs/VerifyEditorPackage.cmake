set(_root "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}")
set(_editor "Editors/0.1.0")

set(_required
    "${_editor}/NexusEditor.exe"
    "${_editor}/EditorManifest.json"
    "${_editor}/.nexus-editor-complete"
    "${_editor}/assets/editor/fonts/Inter-Regular.otf"
    "${_editor}/assets/editor/fonts/Inter-Medium.otf"
    "${_editor}/assets/editor/fonts/Inter-OFL.txt"
    "${_editor}/assets/editor/icons/nexus.ico"
    "${_editor}/assets/editor/icons/asset-preview/README.md"
    "${_editor}/shaders/mesh.vert.spv"
    "${_editor}/shaders/mesh.frag.spv"
    "${_editor}/shaders/hiz_build.comp.spv"
    "${_editor}/shaders/occlusion_cull.comp.spv"
    "${_editor}/Templates/Empty/Template.json"
    "${_editor}/Templates/Empty/Assets/Scripts/.gitkeep"
    "${_editor}/nethost.dll"
    "${_editor}/Runtime/dotnet/dotnet.exe"
    "${_editor}/Runtime/dotnet/host/fxr/10.0.9/hostfxr.dll"
    "${_editor}/Runtime/dotnet/shared/Microsoft.NETCore.App/10.0.9/coreclr.dll"
    "${_editor}/Runtime/dotnet/shared/Microsoft.NETCore.App/10.0.9/hostpolicy.dll"
    "${_editor}/Runtime/dotnet/shared/Microsoft.NETCore.App/10.0.9/System.Private.CoreLib.dll"
    "${_editor}/Managed/Nexus.ScriptCore.dll"
    "${_editor}/Managed/Nexus.ScriptHost.dll"
    "${_editor}/Managed/Nexus.ScriptHost.deps.json"
    "${_editor}/Managed/Nexus.ScriptHost.runtimeconfig.json"
    "${_editor}/Tools/Nexus.ScriptCompiler/Nexus.ScriptCompiler.exe"
    "${_editor}/Tools/Nexus.ScriptCompiler/Nexus.ScriptCompiler.dll"
    "${_editor}/Tools/Nexus.ScriptCompiler/Nexus.ScriptCompiler.deps.json"
    "${_editor}/Tools/Nexus.ScriptCompiler/Nexus.ScriptCompiler.runtimeconfig.json"
    "${_editor}/Tools/Nexus.ScriptCompiler/Microsoft.CodeAnalysis.dll"
    "${_editor}/Tools/Nexus.ScriptCompiler/Microsoft.CodeAnalysis.CSharp.dll"
    "${_editor}/ManagedLicenses.json"
    "${_editor}/Licenses/Managed/dotnet-LICENSE.txt"
    "${_editor}/Licenses/Managed/dotnet-ThirdPartyNotices.txt")
foreach(_file IN LISTS _required)
    if(NOT EXISTS "${_root}/${_file}")
        message(FATAL_ERROR "NexusEditor package is incomplete: missing ${_file}")
    endif()
endforeach()

set(_forbidden_editor_entries
    "${_editor}/Runtime/dotnet/sdk"
    "${_editor}/Runtime/dotnet/packs"
    "${_editor}/Runtime/dotnet/templates"
    "${_editor}/Runtime/dotnet/sdk-manifests")
foreach(_entry IN LISTS _forbidden_editor_entries)
    if(EXISTS "${_root}/${_entry}")
        message(FATAL_ERROR "NexusEditor package contains SDK-only content: ${_entry}")
    endif()
endforeach()

file(GLOB_RECURSE _managed_metadata
    "${_root}/${_editor}/Managed/*.json"
    "${_root}/${_editor}/Tools/Nexus.ScriptCompiler/*.json")
foreach(_metadata IN LISTS _managed_metadata)
    file(READ "${_metadata}" _metadata_text)
    if(_metadata_text MATCHES "([A-Za-z]:[/\\\\](Users|Dev)[/\\\\]|/home/|[/\\\\]\\.nuget[/\\\\])")
        message(FATAL_ERROR
            "Managed package metadata contains a development-machine path: ${_metadata}")
    endif()
endforeach()

file(GLOB _dlls "${_root}/${_editor}/*.dll")
if(NOT _dlls)
    message(FATAL_ERROR "NexusEditor package contains no runtime DLLs")
endif()

set(_forbidden build _CPack_Packages Library Logs Temp ProjectSettings
    src tests assets/models assets/scenes)
if(CMAKE_INSTALL_COMPONENT STREQUAL "Editor")
    list(APPEND _forbidden Hub README-Windows.txt)
endif()
foreach(_entry IN LISTS _forbidden)
    if(EXISTS "${_root}/${_entry}")
        message(FATAL_ERROR "NexusEditor package contains forbidden entry: ${_entry}")
    endif()
endforeach()
message(STATUS "NexusEditor component layout verified: ${_root}/${_editor}")
