cmake_minimum_required(VERSION 3.24)

if(POLICY CMP0207)
    cmake_policy(SET CMP0207 NEW)
endif()

project(SenTwin VERSION 0.1.0 LANGUAGES CXX)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(OpenSSL REQUIRED COMPONENTS Crypto)
    # Linux integrity checks use the system OpenSSL backend instead of BCrypt.
    link_libraries(OpenSSL::Crypto)
    set(CMAKE_BUILD_RPATH_USE_ORIGIN ON)
    set(CMAKE_INSTALL_RPATH "$ORIGIN/lib")
    set(CMAKE_INSTALL_RPATH_USE_LINK_PATH FALSE)
endif()

configure_file(
    "${CMAKE_SOURCE_DIR}/cmake/BuildVersion.h.in"
    "${CMAKE_CURRENT_BINARY_DIR}/generated/BuildVersion.h"
    @ONLY)
include_directories("${CMAKE_CURRENT_BINARY_DIR}/generated")

include(CTest)
option(SENTWIN_BUILD_TESTS_BY_DEFAULT
    "Include native test executables in the default build (normally build tests explicitly)" OFF)

# Managed projects are intentionally isolated from the native default build.
# Build them explicitly with --target SenTwinManaged; dotnet/MSBuild then performs
# project-level incremental evaluation, so native source edits do not rebuild C#.
set(SENTWIN_MANAGED_SOLUTION
    "${CMAKE_CURRENT_SOURCE_DIR}/managed/SenTwin.Managed.slnx")
set(SENTWIN_MANAGED_TEST_PROJECT
    "${CMAKE_CURRENT_SOURCE_DIR}/managed/SenTwin.ScriptTests/SenTwin.ScriptTests.csproj")
find_program(SENTWIN_DOTNET_EXECUTABLE NAMES dotnet)
if(SENTWIN_DOTNET_EXECUTABLE)
    # Linux SDK launchers are often symlinks in /usr/bin. Hosting packs live
    # beside the real dotnet binary, not beside the launcher symlink.
    get_filename_component(SENTWIN_DOTNET_EXECUTABLE "${SENTWIN_DOTNET_EXECUTABLE}" REALPATH)
    get_filename_component(SENTWIN_DEVELOPMENT_DOTNET_ROOT
        "${SENTWIN_DOTNET_EXECUTABLE}" DIRECTORY)
    file(TO_CMAKE_PATH "${SENTWIN_DEVELOPMENT_DOTNET_ROOT}"
        SENTWIN_DEVELOPMENT_DOTNET_ROOT)
endif()

if(WIN32)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(ARM64|arm64|aarch64)$")
        set(SENTWIN_DOTNET_HOST_RID "win-arm64")
    elseif(CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(SENTWIN_DOTNET_HOST_RID "win-x64")
    else()
        set(SENTWIN_DOTNET_HOST_RID "win-x86")
    endif()
    set(SENTWIN_HOSTFXR_FILENAME "hostfxr.dll")
    # Use the DLL import library. The static libnethost archive is built with
    # the release CRT and is therefore not ABI-compatible with MSVC Debug.
    set(SENTWIN_NETHOST_LIBRARY_FILENAME "nethost.lib")
    set(SENTWIN_NETHOST_RUNTIME_FILENAME "nethost.dll")
elseif(APPLE)
    set(SENTWIN_DOTNET_HOST_RID "osx-x64")
    set(SENTWIN_HOSTFXR_FILENAME "libhostfxr.dylib")
    set(SENTWIN_NETHOST_LIBRARY_FILENAME "libnethost.a")
else()
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(ARM64|arm64|aarch64)$")
        set(SENTWIN_DOTNET_HOST_RID "linux-arm64")
    else()
        set(SENTWIN_DOTNET_HOST_RID "linux-x64")
    endif()
    set(SENTWIN_HOSTFXR_FILENAME "libhostfxr.so")
    set(SENTWIN_NETHOST_LIBRARY_FILENAME "libnethost.a")
endif()

if(SENTWIN_DOTNET_EXECUTABLE)
    file(GLOB SENTWIN_DOTNET_HOST_PACKS LIST_DIRECTORIES true
        "${SENTWIN_DEVELOPMENT_DOTNET_ROOT}/packs/Microsoft.NETCore.App.Host.${SENTWIN_DOTNET_HOST_RID}/*")
    list(SORT SENTWIN_DOTNET_HOST_PACKS COMPARE NATURAL ORDER DESCENDING)
    foreach(SENTWIN_DOTNET_HOST_PACK IN LISTS SENTWIN_DOTNET_HOST_PACKS)
        set(SENTWIN_DOTNET_HOST_NATIVE_DIR
            "${SENTWIN_DOTNET_HOST_PACK}/runtimes/${SENTWIN_DOTNET_HOST_RID}/native")
        if(EXISTS "${SENTWIN_DOTNET_HOST_NATIVE_DIR}/nethost.h" AND
           EXISTS "${SENTWIN_DOTNET_HOST_NATIVE_DIR}/${SENTWIN_NETHOST_LIBRARY_FILENAME}")
            break()
        endif()
        unset(SENTWIN_DOTNET_HOST_NATIVE_DIR)
    endforeach()
    file(GLOB SENTWIN_DEVELOPMENT_HOSTFXR_CANDIDATES
        "${SENTWIN_DEVELOPMENT_DOTNET_ROOT}/host/fxr/*/${SENTWIN_HOSTFXR_FILENAME}")
    list(SORT SENTWIN_DEVELOPMENT_HOSTFXR_CANDIDATES
        COMPARE NATURAL ORDER DESCENDING)
endif()

if(NOT SENTWIN_DOTNET_HOST_NATIVE_DIR OR
   NOT SENTWIN_DEVELOPMENT_HOSTFXR_CANDIDATES)
    message(FATAL_ERROR
        ".NET 10 Hosting Pack with nethost and hostfxr is required to build SenTwin DotNetHost")
endif()
list(GET SENTWIN_DEVELOPMENT_HOSTFXR_CANDIDATES 0
    SENTWIN_DEVELOPMENT_HOSTFXR_PATH)

set(SENTWIN_SCRIPT_API_VERSION "1.0.0" CACHE STRING
    "Public SenTwin.ScriptCore API version recorded in EditorManifest")
set(SENTWIN_DOTNET_RUNTIME_VERSION "" CACHE STRING
    "Private Microsoft.NETCore.App 10 runtime version packaged with SenTwinEditor")
if(NOT SENTWIN_DOTNET_RUNTIME_VERSION)
    file(GLOB SENTWIN_DOTNET_10_RUNTIME_CANDIDATES LIST_DIRECTORIES true
        "${SENTWIN_DEVELOPMENT_DOTNET_ROOT}/shared/Microsoft.NETCore.App/10.*")
    list(SORT SENTWIN_DOTNET_10_RUNTIME_CANDIDATES
        COMPARE NATURAL ORDER DESCENDING)
    if(NOT SENTWIN_DOTNET_10_RUNTIME_CANDIDATES)
        message(FATAL_ERROR
            ".NET 10 Microsoft.NETCore.App runtime is required to package SenTwinEditor")
    endif()
    list(GET SENTWIN_DOTNET_10_RUNTIME_CANDIDATES 0
        SENTWIN_DOTNET_RUNTIME_SOURCE_DIR)
    get_filename_component(SENTWIN_DOTNET_RUNTIME_VERSION
        "${SENTWIN_DOTNET_RUNTIME_SOURCE_DIR}" NAME)
else()
    set(SENTWIN_DOTNET_RUNTIME_SOURCE_DIR
        "${SENTWIN_DEVELOPMENT_DOTNET_ROOT}/shared/Microsoft.NETCore.App/${SENTWIN_DOTNET_RUNTIME_VERSION}")
endif()
set(SENTWIN_DOTNET_HOSTFXR_SOURCE_DIR
    "${SENTWIN_DEVELOPMENT_DOTNET_ROOT}/host/fxr/${SENTWIN_DOTNET_RUNTIME_VERSION}")
if(NOT EXISTS "${SENTWIN_DOTNET_RUNTIME_SOURCE_DIR}" OR
   NOT EXISTS "${SENTWIN_DOTNET_HOSTFXR_SOURCE_DIR}/${SENTWIN_HOSTFXR_FILENAME}")
    message(FATAL_ERROR
        "Private .NET runtime ${SENTWIN_DOTNET_RUNTIME_VERSION} must contain matching Microsoft.NETCore.App and hostfxr")
endif()

file(GLOB_RECURSE SENTWIN_MANAGED_INPUTS CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/managed/*.cs"
    "${CMAKE_CURRENT_SOURCE_DIR}/managed/*.csproj"
    "${CMAKE_CURRENT_SOURCE_DIR}/managed/*.props"
    "${CMAKE_CURRENT_SOURCE_DIR}/managed/*.slnx"
    "${CMAKE_CURRENT_SOURCE_DIR}/tools/SenTwin.ScriptCompiler/*.cs"
    "${CMAKE_CURRENT_SOURCE_DIR}/tools/SenTwin.ScriptCompiler/*.csproj")

if(SENTWIN_DOTNET_EXECUTABLE)
    add_custom_target(SenTwinManaged
        COMMAND "${SENTWIN_DOTNET_EXECUTABLE}" build
            "${SENTWIN_MANAGED_SOLUTION}"
            --configuration "$<IF:$<BOOL:$<CONFIG>>,$<CONFIG>,Debug>"
            --nologo
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        SOURCES ${SENTWIN_MANAGED_INPUTS}
        COMMENT "Building SenTwin managed projects (incremental)"
        VERBATIM)

    add_custom_target(SenTwinManagedTests
        COMMAND "${SENTWIN_DOTNET_EXECUTABLE}" run
            --project "${SENTWIN_MANAGED_TEST_PROJECT}"
            --configuration "$<IF:$<BOOL:$<CONFIG>>,$<CONFIG>,Debug>"
            --no-build
            --nologo
        DEPENDS SenTwinManaged
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        COMMENT "Running SenTwin managed tests"
        VERBATIM)

    # This staging target is intentionally not part of the default native build.
    # It is invoked by the formal Editor package target, and dotnet publish keeps
    # its own project-level incremental state between package builds.
    set(SENTWIN_MANAGED_PACKAGE_ROOT
        "${CMAKE_CURRENT_BINARY_DIR}/managed-package/$<CONFIG>")
    add_custom_target(SenTwinManagedDistribution
        COMMAND "${CMAKE_COMMAND}" -E make_directory
            "${SENTWIN_MANAGED_PACKAGE_ROOT}/Managed"
            "${SENTWIN_MANAGED_PACKAGE_ROOT}/Tools/SenTwin.ScriptCompiler"
        COMMAND "${SENTWIN_DOTNET_EXECUTABLE}" publish
            "${CMAKE_CURRENT_SOURCE_DIR}/managed/SenTwin.ScriptHost/SenTwin.ScriptHost.csproj"
            --configuration "$<IF:$<BOOL:$<CONFIG>>,$<CONFIG>,Release>"
            --no-self-contained
            --output "${SENTWIN_MANAGED_PACKAGE_ROOT}/Managed"
            --nologo
        COMMAND "${SENTWIN_DOTNET_EXECUTABLE}" publish
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/SenTwin.ScriptCompiler/SenTwin.ScriptCompiler.csproj"
            --configuration "$<IF:$<BOOL:$<CONFIG>>,$<CONFIG>,Release>"
            --no-self-contained
            --output "${SENTWIN_MANAGED_PACKAGE_ROOT}/Tools/SenTwin.ScriptCompiler"
            --nologo
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        SOURCES ${SENTWIN_MANAGED_INPUTS}
        COMMENT "Staging managed Editor distribution (incremental)"
        VERBATIM)
    # The build and publish commands share MSBuild intermediate directories.
    # Serialize them when Editor and its install target are built in parallel.
    add_dependencies(SenTwinManagedDistribution SenTwinManaged)

    if(BUILD_TESTING)
        add_test(NAME SenTwinManagedTests
            COMMAND "${SENTWIN_DOTNET_EXECUTABLE}" run
                --project "${SENTWIN_MANAGED_TEST_PROJECT}"
                --configuration "$<IF:$<BOOL:$<CONFIG>>,$<CONFIG>,Debug>"
                --nologo)
        set_tests_properties(SenTwinManagedTests PROPERTIES LABELS Managed)
    endif()
else()
    add_custom_target(SenTwinManaged
        COMMAND "${CMAKE_COMMAND}" -E echo
            "dotnet was not found; install the .NET 10 SDK to build SenTwinManaged"
        COMMAND "${CMAKE_COMMAND}" -E false
        VERBATIM)
    add_custom_target(SenTwinManagedDistribution DEPENDS SenTwinManaged)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_library(SenTwinRuntimeHostServices STATIC
    src/runtime/RuntimeIdentity.h
    src/runtime/RuntimeResourcePaths.h
    src/runtime/ScriptAssemblyCatalog.h
    src/runtime/RuntimeServiceLifecycle.h
    src/runtime/RuntimeServiceLifecycle.cpp)
target_include_directories(SenTwinRuntimeHostServices PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
if(MSVC)
    # Visual Studio may compile several translation units from one target in
    # parallel even when the outer build uses -j 1. Serialize access to each
    # target's program database to avoid intermittent C1041 failures.
    add_compile_options(/utf-8 /FS)
endif()

include(cmake/TextEditing.cmake)

add_library(SenTwinDotNetHost STATIC
    src/runtime/DotNetHost.h
    src/runtime/DotNetHost.cpp
    src/runtime/NativeManagedBridge.h
    src/runtime/NativeManagedBridge.cpp
    src/runtime/CameraQueryBridge.cpp
    src/runtime/LocalLightBridge.h src/runtime/LocalLightBridge.cpp
    src/runtime/RuntimeLocalLight.h src/runtime/RuntimeLocalLight.cpp
    src/scene/GameObjectId.cpp
    src/input/InputActionSnapshot.cpp
    src/input/InputActionRuntime.cpp
    src/input/InputDeviceState.cpp)
target_include_directories(SenTwinDotNetHost
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src"
    PRIVATE "${SENTWIN_DOTNET_HOST_NATIVE_DIR}")
if(NOT WIN32)
    target_compile_definitions(SenTwinDotNetHost PRIVATE NETHOST_USE_AS_STATIC)
endif()
target_link_libraries(SenTwinDotNetHost PRIVATE
    "${SENTWIN_DOTNET_HOST_NATIVE_DIR}/${SENTWIN_NETHOST_LIBRARY_FILENAME}"
    ${CMAKE_DL_LIBS})

find_package(Vulkan REQUIRED)
find_package(glfw3 CONFIG REQUIRED)
find_package(glm CONFIG REQUIRED)
find_package(spdlog CONFIG REQUIRED)
find_package(imgui CONFIG REQUIRED)
find_package(imguizmo CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(minizip CONFIG REQUIRED)
find_package(assimp CONFIG REQUIRED)
find_package(meshoptimizer CONFIG REQUIRED)
find_package(Jolt CONFIG REQUIRED)
find_package(Threads REQUIRED)
find_package(OpenGL REQUIRED)
find_path(STB_INCLUDE_DIR stb_image.h REQUIRED)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # The Linux Editor supports authoring and Play. Player publication remains
    # a separate Windows-only target until its runtime has been ported.
    set(SENTWIN_SCRIPT_COMPILER_SUFFIX "")
else()
    set(SENTWIN_SCRIPT_COMPILER_SUFFIX "${CMAKE_EXECUTABLE_SUFFIX}")
endif()

# Pure, call-scoped coordinate/geometry queries. No editor, window, Scene,
# renderer, Physics backend or managed-runtime dependencies.
add_library(SenTwinCoordinateQueries STATIC
    src/math/QueryResult.h
    src/math/QueryNumeric.h
    src/math/Ray.h
    src/math/GeometryQuery.h src/math/GeometryQuery.cpp
    src/math/ScreenMapping.h src/math/ScreenMapping.cpp
    src/math/CoordinateQuery.h src/math/CoordinateQuery.cpp)
target_sources(SenTwinCoordinateQueries PRIVATE src/math/ViewportInteraction.h src/math/ViewportInteraction.cpp)
target_include_directories(SenTwinCoordinateQueries PUBLIC src)
target_link_libraries(SenTwinCoordinateQueries PUBLIC glm::glm)

# The managed host adapter translates callback-scoped RuntimeBehavior values
# and transform mutations, but remains renderer/Vulkan independent.
target_link_libraries(SenTwinDotNetHost PRIVATE
    glm::glm nlohmann_json::nlohmann_json SenTwinCoordinateQueries)

find_program(GLSLANG_VALIDATOR
    NAMES glslangValidator
    HINTS "$ENV{VULKAN_SDK}/Bin"
)

if(NOT GLSLANG_VALIDATOR)
    message(FATAL_ERROR "glslangValidator not found. Install Vulkan SDK and ensure VULKAN_SDK is set.")
endif()

set(SHADER_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/shaders")
set(SHADER_BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders")
set(SHADER_SOURCES
    "${SHADER_SOURCE_DIR}/player_present.vert"
    "${SHADER_SOURCE_DIR}/player_present.frag"
    "${SHADER_SOURCE_DIR}/view_display.frag"
    "${SHADER_SOURCE_DIR}/selection_mask.vert"
    "${SHADER_SOURCE_DIR}/selection_mask.frag"
    "${SHADER_SOURCE_DIR}/selection_outline.frag"
    "${SHADER_SOURCE_DIR}/mesh.vert"
    "${SHADER_SOURCE_DIR}/mesh_skin.vert"
    "${SHADER_SOURCE_DIR}/mesh.frag"
    "${SHADER_SOURCE_DIR}/mesh_point_shadow.frag"
    "${SHADER_SOURCE_DIR}/procedural_sky.vert"
    "${SHADER_SOURCE_DIR}/procedural_sky.frag"
    "${SHADER_SOURCE_DIR}/grid.vert"
    "${SHADER_SOURCE_DIR}/grid.frag"
    "${SHADER_SOURCE_DIR}/runtime_ui_rect.vert"
    "${SHADER_SOURCE_DIR}/runtime_ui_world.vert"
    "${SHADER_SOURCE_DIR}/runtime_ui_rect.frag"
    "${SHADER_SOURCE_DIR}/runtime_ui_text.vert"
    "${SHADER_SOURCE_DIR}/runtime_ui_text.frag"
    "${SHADER_SOURCE_DIR}/runtime_ui_texture.vert"
    "${SHADER_SOURCE_DIR}/runtime_ui_texture.frag"
    "${SHADER_SOURCE_DIR}/asset_preview_model.vert"
    "${SHADER_SOURCE_DIR}/asset_preview_model.frag"
    "${SHADER_SOURCE_DIR}/asset_preview_material.vert"
    "${SHADER_SOURCE_DIR}/asset_preview_material.frag"
    "${SHADER_SOURCE_DIR}/shadow_depth.vert"
    "${SHADER_SOURCE_DIR}/spot_shadow_depth.vert"
    "${SHADER_SOURCE_DIR}/spot_shadow_depth.frag"
    "${SHADER_SOURCE_DIR}/hiz_build.comp"
    "${SHADER_SOURCE_DIR}/occlusion_cull.comp"
)

set(SHADER_BINARIES)
foreach(SHADER_SOURCE ${SHADER_SOURCES})
    get_filename_component(SHADER_NAME "${SHADER_SOURCE}" NAME)
    set(SHADER_BINARY "${SHADER_BINARY_DIR}/${SHADER_NAME}.spv")

    add_custom_command(
        OUTPUT "${SHADER_BINARY}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${SHADER_BINARY_DIR}"
        COMMAND "${GLSLANG_VALIDATOR}" -V "${SHADER_SOURCE}" -o "${SHADER_BINARY}"
        DEPENDS "${SHADER_SOURCE}" "${SHADER_SOURCE_DIR}/material_surface.glsl"
            "${SHADER_SOURCE_DIR}/model_vertex.glsl"
            "${SHADER_SOURCE_DIR}/material_alpha.glsl"
            "${SHADER_SOURCE_DIR}/spot_shadow.glsl"
            "${SHADER_SOURCE_DIR}/point_shadow.glsl"
            "${SHADER_SOURCE_DIR}/normal_surface.glsl"
            "${SHADER_SOURCE_DIR}/display_transform.glsl"
            "${SHADER_SOURCE_DIR}/pbr_lighting.glsl"
            "${SHADER_SOURCE_DIR}/environment_lighting.glsl"
        COMMENT "Compiling shader ${SHADER_NAME}"
        VERBATIM
    )

    list(APPEND SHADER_BINARIES "${SHADER_BINARY}")
endforeach()

add_custom_target(CompileShaders DEPENDS ${SHADER_BINARIES})

set(SENTWIN_CORE_SOURCES
    src/core/Log.h
    src/core/Log.cpp
    src/core/Utf8Path.h
    src/core/EditorRuntimeContext.h
    src/core/EditorRuntimeContext.cpp
    src/core/ProjectContext.h
    src/core/ProjectContext.cpp
    src/core/ProjectSettingsService.h
    src/core/ProjectSettingsService.cpp
    src/core/BuildSettings.h
    src/core/BuildSettingsService.h
    src/core/BuildSettingsService.cpp
    src/core/ProjectDescriptor.h
    src/core/ProjectDescriptor.cpp
    src/core/EngineVersionCompatibility.h
    src/core/EditorStartupValidator.h
    src/core/EditorStartupValidator.cpp
    src/hub/EditorManifest.h
    src/hub/EditorManifest.cpp
    src/hub/EditorInstallation.h
    src/hub/EditorInstallation.cpp
    src/core/ProjectLoader.h
    src/core/ProjectLoader.cpp
    src/core/ProjectCreationService.h
    src/core/ProjectCreationService.cpp
    src/core/EditorCommandLine.h
    src/core/EditorCommandLine.cpp
    src/core/EditorStartupProgress.cpp
    src/core/EditorStartupProjectSelector.h
    src/core/EditorStartupProjectSelector.cpp
    src/core/EditorUserDataContext.h
    src/core/EditorUserDataContext.cpp
    src/core/HubUserDataContext.h
    src/core/HubUserDataContext.cpp
    src/core/RecentProjectsStore.h
    src/core/RecentProjectsStore.cpp
    src/Camera.h
    src/Camera.cpp
)

set(SENTWIN_SHARED_RUNTIME_SOURCES
    src/runtime/SceneCameraQuery.h src/runtime/SceneCameraQuery.cpp
    src/physics/PhysicsSceneBridge.h
    src/physics/PhysicsSceneBridge.cpp
    src/physics/PhysicsScriptAccess.h
    src/physics/PhysicsScriptAccess.cpp
    src/runtime/RuntimeBehavior.h
    src/runtime/RuntimeBehavior.cpp
    src/runtime/ScriptDiagnostic.h
    src/runtime/RuntimeBehaviorRegistry.h
    src/runtime/RuntimeBehaviorRegistry.cpp
    src/runtime/RuntimeBehaviorWorld.h
    src/runtime/RuntimeFixedStepClock.h
    src/runtime/RuntimeBehaviorWorld.cpp
    src/runtime/RotatorBehavior.h
    src/runtime/RotatorBehavior.cpp
    src/runtime/ValidationBehaviors.h
    src/runtime/ValidationBehaviors.cpp
    src/runtime/ScriptRuntime.h
    src/runtime/ScriptRuntime.cpp
    src/runtime/CSharpScriptRuntime.h
    src/runtime/CSharpScriptRuntime.cpp
)

set(SENTWIN_EDITOR_SOURCES
    src/editor/CoordinateQueryDiagnostics.h src/editor/CoordinateQueryDiagnostics.cpp
    src/build/PlayerBuildPreflight.h
    src/build/PlayerBuildPreflight.cpp
    src/build/PlayerDependencyCollector.h
    src/build/PlayerDependencyCollector.cpp
    src/build/PlayerDataBuilder.h
    src/build/PlayerDataBuilder.cpp
    src/build/PlayerBuildService.h
    src/build/PlayerBuildService.cpp
    src/editor/BuildSettingsWindowModel.h
    src/editor/BuildSettingsWindowModel.cpp
    src/editor/BuildSettingsPanel.h
    src/editor/BuildSettingsPanel.cpp
    src/editor/ProjectDiagnosticsPanel.h
    src/editor/ProjectDiagnosticsPanel.cpp
    src/editor/ProfilerPanel.h
    src/editor/ProfilerPanel.cpp
    src/editor/ProfilerSession.h
    src/editor/ProfilerModel.h
    src/editor/BuildSettingsBuildController.h
    src/editor/BuildSettingsBuildController.cpp
    src/core/PlatformShell.h
    src/core/PlatformShell.cpp
    src/editor/preview/AssetPreviewTypes.h
    src/editor/preview/IAssetPreviewProvider.h
    src/editor/preview/AssetPreviewRegistry.h
    src/editor/preview/AssetPreviewRegistry.cpp
    src/editor/preview/AssetPreviewService.h
    src/editor/preview/AssetPreviewService.cpp
    src/editor/preview/AssetPreviewApplicationSession.h
    src/editor/preview/AssetPreviewApplicationSession.cpp
    src/editor/preview/ProjectAssetPreviewProviders.h
    src/editor/preview/ProjectAssetPreviewProviders.cpp
    src/editor/preview/ModelPreviewSource.cpp
    src/rhi/vulkan/preview/VulkanModelPreviewPublication.cpp
    src/editor/preview/TexturePreviewProvider.h
    src/editor/preview/TexturePreviewProvider.cpp
    src/editor/preview/TexturePreviewGpuBridge.h
    src/editor/preview/TexturePreviewGpuBridge.cpp
    src/editor/preview/MaterialPreviewProvider.h
    src/editor/preview/MaterialPreviewProvider.cpp
    src/editor/preview/ModelPreviewProvider.h
    src/editor/preview/ModelPreviewProvider.cpp
    src/editor/EditorProjectLifecycle.h
    src/editor/EditorProjectLifecycle.cpp
    src/editor/EditorProjectScriptServices.h
    src/editor/EditorProjectScriptServices.cpp
    src/editor/EditorSelection.h
    src/editor/EditorSelection.cpp
    src/editor/EditorCamera.h
    src/editor/EditorCamera.cpp
    src/editor/EditorConsole.h
    src/editor/EditorConsole.cpp
    src/editor/EditorProjectPanel.h
    src/editor/EditorProjectPanel.cpp
    src/editor/MaterialAssetCreationService.cpp
    src/editor/MaterialAssetEditCoordinator.cpp
    src/editor/EnvironmentImportCoordinator.cpp
    src/assets/environment/EnvironmentImportJob.cpp
    src/editor/MaterialTextureReference.cpp
    src/editor/ProjectFileOperations.cpp
    src/editor/PrefabCreationProjectUpdater.h
    src/editor/PrefabCreationProjectUpdater.cpp
    src/editor/PrefabSourceLinkService.h
    src/editor/PrefabSourceLinkService.cpp
    src/editor/HierarchyPrefabSavePolicy.h
    src/editor/ProjectPrefabDropPolicy.h
    src/editor/ModelImportJob.h
    src/editor/ModelImportJob.cpp
    src/editor/ModelDeleteJob.h
    src/editor/ModelDeleteJob.cpp
    src/editor/ScriptCompileJob.h
    src/editor/ScriptCompileJob.cpp
    src/editor/ScriptSourceState.cpp
    src/editor/ScriptCompilationQuery.h
    src/editor/ScriptCompilationService.h
    src/editor/ScriptCompilationService.cpp
    src/editor/ScriptInspectorModel.h
    src/editor/ScriptInspectorModel.cpp
    src/editor/EditorLayer.h
    src/editor/EditorLayer.cpp
    src/editor/EditorUIEditorPanel.cpp
    src/editor/UIEditorPreview.cpp
    src/editor/UIEditorOverlapMenu.cpp
    src/editor/EditorInspectorModel.h
    src/editor/EditorInspectorModel.cpp
    src/editor/EditorTransformEditTransaction.h
    src/editor/EditorTransformEditTransaction.cpp
    src/editor/IEditorCommand.h
    src/editor/EditorCommandStack.h
    src/editor/EditorCommandStack.cpp
    src/editor/EditorTransaction.h
    src/editor/EditorTransaction.cpp
    src/editor/SceneRevisionState.h
    src/editor/SceneRevisionState.cpp
    src/editor/SceneLoadRequestState.h
    src/editor/PlayModeIdentity.h
    src/editor/PlayModeIdentity.cpp
    src/editor/EditorPlayModeController.h
    src/editor/EditorPlayModeController.cpp
    src/editor/PlayEnterPreflight.h
    src/editor/PlayEnterPreflight.cpp
    src/editor/EditorPlaySessionSnapshot.h
    src/scene/ScriptComponent.h
    src/scene/ScriptComponent.cpp
    src/scene/SceneRestoreTransaction.h
    src/scene/SceneRestoreNotification.h
    src/scene/SceneRestoreTransaction.cpp
    src/editor/EditorShortcutRouting.h
    src/editor/TransformCommandOperation.h
    src/editor/TransformCommand.h
    src/editor/TransformCommand.cpp
    src/editor/GameObjectPropertyCommands.h
    src/editor/GameObjectPropertyCommands.cpp
    src/editor/ComponentPropertyCommand.h
    src/editor/ComponentPropertyCommand.cpp
    src/editor/AddComponentCommand.h
    src/editor/AddComponentCommand.cpp
    src/editor/RemoveComponentCommand.h
    src/editor/RemoveComponentCommand.cpp
    src/editor/InspectorComponentMenu.h
    src/editor/InspectorComponentMenu.cpp
    src/editor/SetMaterialReferenceCommand.h
    src/editor/SetMaterialReferenceCommand.cpp
    src/editor/SetMeshReferenceCommand.h
    src/editor/SetMeshReferenceCommand.cpp
    src/editor/SetModelReferenceCommand.h
    src/editor/SetModelReferenceCommand.cpp
    src/editor/AssetReferenceDropRouting.h
    src/editor/CreateGameObjectCommand.h
    src/editor/CreateGameObjectCommand.cpp
    src/editor/DeleteGameObjectCommand.h
    src/editor/DeleteGameObjectCommand.cpp
    src/editor/DuplicateGameObjectCommand.h
    src/editor/DuplicateGameObjectCommand.cpp
    src/editor/InstantiatePrefabCommand.h
    src/editor/InstantiatePrefabCommand.cpp
    src/editor/ConvertLegacyModelCommand.cpp
    src/scene/LegacyModelConversion.cpp
    src/editor/PrefabInstanceCommand.h
    src/editor/PrefabInstanceCommand.cpp
    src/editor/PrefabApplyPlan.h
    src/editor/PrefabApplyPlan.cpp
    src/editor/PrefabApplyCommand.h
    src/editor/PrefabApplyCommand.cpp
    src/editor/ReparentGameObjectCommand.h
    src/editor/ReparentGameObjectCommand.cpp
    src/editor/ScenePickingPolicy.h
    src/editor/EditorTaskViewModel.h
    src/editor/EditorTaskViewModel.cpp
    src/editor/EditorBackgroundTasksPanel.h
    src/editor/EditorBackgroundTasksPanel.cpp
    src/editor/EditorPlaybackToolbar.cpp
    src/editor/EditorPlaybackToolbar.h
    src/editor/EditorSceneSession.h
    src/editor/EditorSceneSession.cpp
    src/editor/EditorSceneDocumentState.h
    src/editor/EditorSceneDocumentState.cpp
    src/editor/EditorHierarchyFilter.h
    src/editor/EditorHierarchyFilter.cpp
    src/editor/EditorTheme.h
    src/editor/EditorTheme.cpp
    src/editor/EditorIconAtlas.h
    src/editor/EditorIconAtlas.cpp
    src/editor/HierarchyPresentation.cpp
    src/editor/HierarchyController.cpp
    src/editor/HierarchyPanel.cpp
    src/editor/InspectorPanel.h
    src/editor/InspectorPanel.cpp
    src/editor/InspectorSelectionEdit.cpp
    src/editor/InspectorPropertyEdit.cpp
    src/editor/InspectorPropertyEditCoordinator.cpp
    src/editor/InspectorEditController.cpp
    src/editor/InspectorResourceController.cpp
    src/editor/ModelComponentDrawer.cpp
    src/editor/MeshRendererComponentDrawer.cpp
    src/editor/TransformComponentDrawer.cpp
    src/editor/CameraComponentDrawer.cpp
    src/editor/ColliderComponentDrawer.cpp
    src/editor/UIComponentDrawers.cpp
    src/editor/ScriptComponentDrawer.cpp
    src/editor/AssetInspectorPanel.cpp
    src/editor/AssetInspectorActions.cpp
    src/editor/InspectorObjectController.cpp
    src/editor/BehaviorComponentDrawer.cpp
    src/editor/InspectorPrefabSection.cpp
    src/editor/ScriptInspectorController.cpp
    src/editor/RigidbodyComponentDrawer.cpp
    src/editor/DirectionalLightComponentDrawer.cpp
    src/editor/LocalLightComponentDrawer.cpp
    src/editor/LocalLightGizmoGeometry.h
    src/editor/LocalLightGizmoGeometry.cpp
    src/editor/LocalLightGizmo.h
    src/editor/LocalLightGizmo.cpp
    src/editor/EditorPicker.h
    src/editor/EditorPicker.cpp
    src/editor/ImGuiLayer.h
    src/editor/ImGuiLayer.cpp
    src/editor/ProjectDirectoryCache.h
    src/editor/ProjectDirectoryCache.cpp
    src/editor/ProjectAssetEventQueue.h
    src/editor/ProjectAssetEventQueue.cpp
    src/editor/InputActionAssetCreationService.h
    src/editor/InputActionAssetCreationService.cpp
    src/editor/InputActionsEditorModel.h
    src/editor/InputActionsEditorModel.cpp
)

set(SENTWIN_INPUT_SOURCES
    src/input/WindowsTextInput.cpp
    src/input/InputTypes.h
    src/input/InputDeviceState.h
    src/input/InputDeviceState.cpp
    src/input/PlatformInputBackend.h
    src/input/InputRouter.h
    src/input/InputRouter.cpp
    src/input/InputActionDefinition.h
    src/input/InputActionRuntime.h
    src/input/InputActionRuntime.cpp
    src/input/InputActionSnapshot.h
    src/input/InputActionSnapshot.cpp
    src/input/InputSystem.h
    src/input/InputSystem.cpp
    src/input/GlfwInputKeyMap.h
    src/input/GlfwInputKeyMap.cpp
    src/input/GLFWPlatformInputBackend.h
    src/input/GLFWPlatformInputBackend.cpp)

set(SENTWIN_ASSET_SOURCES
    src/assets/AssetHandle.h
    src/assets/core/AssetBounds.h
    src/assets/core/AssetBounds.cpp
    src/assets/core/AssetCoordinateSystem.h
    src/assets/core/AssetRef.h
    src/assets/artifact/ArtifactHeader.h
    src/assets/artifact/ArtifactHeader.cpp
    src/assets/artifact/ModelArtifact.h
    src/assets/artifact/ModelArtifact.cpp
    src/assets/environment/EnvironmentAsset.cpp
    src/assets/artifact/ModelContainerArtifact.h
    src/assets/artifact/ModelContainerArtifact.cpp
    src/assets/artifact/PersistentArtifactRegistry.h
    src/assets/artifact/PersistentArtifactRegistry.cpp
    src/assets/artifact/RegistryIndexVerification.cpp
    src/assets/RegistryVerificationJob.h
    src/assets/registry/AssetRegistryEntry.h
    src/assets/registry/AssetRegistryEntry.cpp
    src/assets/registry/AssetRegistry.h
    src/assets/registry/AssetRegistry.cpp
    src/assets/registry/AssetRegistryScanner.h
    src/assets/registry/AssetRegistryScanner.cpp
    src/assets/prefab/PrefabAssetIdentity.h
    src/assets/prefab/PrefabAssetIdentity.cpp
    src/assets/input/InputActionAssetIdentity.h
    src/assets/input/InputActionAssetIdentity.cpp
    src/assets/registry/AssetRegistryDiff.h
    src/assets/registry/AssetRegistryDiff.cpp
    src/assets/registry/ArtifactRegistryScanner.h
    src/assets/registry/ArtifactRegistryScanner.cpp
    src/assets/model/MeshVertexStreams.h
    src/assets/model/MeshVertexStreams.cpp
    src/assets/model/ModelMeshAsset.h
    src/assets/model/ModelMeshAsset.cpp
    src/assets/model/ModelAsset.h
    src/assets/model/ModelAsset.cpp
    src/assets/texture/TextureAsset.h
    src/assets/texture/TextureAsset.cpp
    src/assets/texture/DefaultTextureAssets.h
    src/assets/texture/DefaultTextureAssets.cpp
    src/assets/material/CpuMaterialAsset.h
    src/assets/material/CpuMaterialAsset.cpp
    src/assets/import/ImportTypes.h
    src/assets/import/ImportTypes.cpp
    src/assets/import/IMeshImporter.h
    src/assets/import/ModelSourceMeta.h
    src/assets/import/ModelSourceMeta.cpp
    src/assets/import/ModelImportTransaction.h
    src/assets/import/ModelImportTransaction.cpp
    src/assets/import/ModelAssetDeletionService.h
    src/assets/import/ModelAssetDeletionService.cpp
    src/assets/AssetManager.h
    src/assets/AssetManager.cpp
    src/assets/CpuAssetCache.h
    src/assets/CpuAssetCache.cpp
    src/assets/AssetLoadJob.h
    src/assets/AssetLoadJob.cpp
    src/assets/AssetUuid.h
    src/assets/AssetUuid.cpp
    src/assets/MaterialAsset.h
    src/assets/MaterialAssetSerializer.h
    src/assets/MaterialAssetSerializer.cpp
)

set(SENTWIN_INPUT_ASSET_SOURCES
    src/assets/input/InputActionAssetSerializer.h
    src/assets/input/InputActionAssetSerializer.cpp
    src/assets/input/InputActionAssetLoadService.h
    src/assets/input/InputActionAssetLoadService.cpp
)

set(SENTWIN_SCENE_SOURCES
    src/runtime/RuntimeLocalLight.h src/runtime/RuntimeLocalLight.cpp
    src/runtime/SceneRuntimeMutation.h
    src/runtime/SceneRuntimeMutation.cpp
    src/assets/prefab/PrefabAssetSerializer.h
    src/assets/prefab/PrefabAssetSerializer.cpp
    src/assets/prefab/PrefabCreationService.h
    src/assets/prefab/PrefabCreationService.cpp
    src/scene/GameObjectId.h
    src/scene/GameObjectId.cpp
    src/scene/Component.h
    src/scene/BehaviorComponent.h
    src/scene/BehaviorComponent.cpp
    src/scene/ScriptComponent.h
    src/scene/ScriptComponent.cpp
    src/scene/ComponentSnapshot.h
    src/scene/ComponentSnapshot.cpp
    src/scene/SceneComponentMutation.h
    src/editor/ComponentDescriptorRegistry.h
    src/editor/ComponentDescriptorRegistry.cpp
    src/scene/ComponentProperty.h
    src/scene/ComponentProperty.cpp
    src/scene/ComponentPropertyRegistry.h
    src/scene/ComponentPropertyRegistry.cpp
    src/scene/AssetReference.h
    src/scene/AssetReference.cpp
    src/scene/GameObject.h
    src/scene/GameObject.cpp
    src/scene/TransformComponent.h
    src/scene/TransformComponent.cpp
    src/scene/ComponentPropertyId.h
    src/scene/GameObjectHierarchy.h
    src/scene/GameObjectHierarchy.cpp
    src/scene/GameObjectContainer.h
    src/scene/GameObjectContainer.cpp
    src/scene/GameObjectSubtreeSnapshot.h
    src/scene/GameObjectSubtreeSnapshot.cpp
    src/scene/GameObjectSubtreeSnapshotClone.cpp
    src/scene/SceneAuthoringSnapshot.h
    src/scene/SceneAuthoringSnapshot.cpp
    src/scene/PrefabData.h
    src/scene/PrefabData.cpp
    src/scene/PrefabDataBuilder.h
    src/scene/PrefabDataBuilder.cpp
    src/scene/PrefabInstantiationService.h
    src/scene/PrefabInstantiationService.cpp
    src/scene/PrefabInstanceSyncService.h
    src/scene/PrefabInstanceSyncService.cpp
    src/scene/PrefabOverrideService.h
    src/scene/PrefabOverrideService.cpp
    src/scene/CandidateSceneState.h
    src/scene/CandidateSceneState.cpp
    src/scene/ModelComponent.h
    src/scene/ModelComponent.cpp
    src/scene/MeshRendererComponent.h
    src/scene/MeshRendererComponent.cpp
    src/scene/CameraComponent.h
    src/scene/CameraComponent.cpp
    src/scene/ColliderComponent.h
    src/scene/RigidbodyComponent.h
    src/scene/DirectionalLightComponent.h
    src/scene/LocalLightData.h
    src/scene/PointLightComponent.h
    src/scene/SpotLightComponent.h
    src/scene/LocalLightSerialization.h
    src/scene/DirectionalLightComponent.cpp
    src/scene/DirectionalShadowViewBuilder.h
    src/scene/DirectionalShadowViewBuilder.cpp
    src/scene/LocalLightRenderData.h
    src/scene/LocalLightViewBuilder.h
    src/scene/LocalLightViewBuilder.cpp
    src/scene/DirectionalShadowMaterial.h
    src/scene/DirectionalShadowMaterial.cpp
    src/scene/ShadowCasterCollector.h
    src/scene/ShadowCasterCollector.cpp
    src/scene/CameraObject.h
    src/scene/CameraObject.cpp
    src/scene/LightObject.h
    src/scene/ModelInstance.h
    src/scene/ModelInstance.cpp
    src/scene/ModelInitialCoverage.h
    src/scene/ModelInitialCoverage.cpp
    src/scene/RenderProxy.h
    src/scene/RenderProxy.cpp
    src/scene/Material.h
    src/scene/MeshAsset.h
    src/scene/MeshAsset.cpp
    src/scene/SceneRenderData.h
    src/scene/Scene.h
    src/scene/Scene.cpp
    src/scene/Transform.h
    src/scene/Transform.cpp
    src/scene/Frustum.h
    src/scene/Frustum.cpp
    src/scene/ChunkPriorityCalculator.h
    src/scene/ChunkPriorityCalculator.cpp
    src/scene/ChunkDemandSet.h
    src/scene/ChunkDemandSet.cpp
    src/scene/ModelRuntimeResourceReferences.h
    src/scene/ModelRuntimeResourceReferences.cpp
    src/scene/LodResidencyController.h
    src/scene/LodResidencyController.cpp
)

set(SENTWIN_VULKAN_SOURCES
    src/VulkanCommon.h
    src/VulkanApp.h
    src/VulkanApp.cpp
    src/VulkanContext.h
    src/VulkanContext.cpp
    src/VulkanSwapchain.h
    src/VulkanSwapchain.cpp
    src/VulkanOffscreenRenderTarget.h
    src/VulkanOffscreenRenderTarget.cpp
    src/rhi/vulkan/VulkanSelectionOutline.cpp
    src/VulkanBufferUtils.h
    src/VulkanBufferUtils.cpp
    src/PrimitiveMeshFactory.h
    src/PrimitiveMeshFactory.cpp
    src/VulkanMesh.h
    src/VulkanMesh.cpp
    src/VulkanRenderer.h
    src/VulkanRenderer.cpp
)

set(SENTWIN_RUNTIME_UI_SOURCES
    src/runtime/ui/RuntimeUiTypes.h
    src/runtime/ui/RuntimeUiTypes.cpp
    src/runtime/ui/RuntimeUiContracts.h
    src/runtime/ui/RuntimeUiSession.h
    src/runtime/ui/RuntimeUiSession.cpp
    src/runtime/ui/RuntimeFont.h
    src/runtime/ui/RuntimeFont.cpp
    src/runtime/ui/UITextLayout.h
    src/runtime/ui/UITextLayout.cpp
    src/runtime/ui/SceneUITextVisuals.h
    src/runtime/ui/UIRuntimeLayoutSystem.h
    src/runtime/ui/UIRuntimeLayoutSystem.cpp
    src/runtime/ui/SceneUILayoutSnapshot.h)
list(APPEND SENTWIN_RUNTIME_UI_SOURCES
    src/runtime/ui/SceneUIButtonHitRouting.h)
list(APPEND SENTWIN_RUNTIME_UI_SOURCES
    src/runtime/ui/UIWorldCanvasGeometry.h src/runtime/ui/UIWorldCanvasGeometry.cpp
    src/runtime/ui/SceneUIWorldCanvas.h)
list(APPEND SENTWIN_RUNTIME_UI_SOURCES
    src/runtime/ui/UIDrawCommand.h
    src/runtime/ui/UIDrawCommand.cpp
    src/runtime/ui/UIHitTester.h
    src/runtime/ui/UIHitTester.cpp
    src/runtime/ui/RuntimeUIPointerEventSystem.h
    src/runtime/ui/RuntimeUIPointerEventSystem.cpp
    src/runtime/ui/RuntimeUIKeyboardEventSystem.h
    src/runtime/ui/RuntimeUIKeyboardEventSystem.cpp)
list(APPEND SENTWIN_RUNTIME_UI_SOURCES
    src/runtime/ui/RuntimeUIInputFieldSystem.cpp)
list(APPEND SENTWIN_RUNTIME_UI_SOURCES
    src/runtime/ui/UIWorldPointer.h src/runtime/ui/UIWorldPointer.cpp
    src/runtime/ui/SceneUIInteractionCache.h src/runtime/ui/SceneUIInteractionCache.cpp)

set(SENTWIN_PLATFORM_SOURCES
    src/platform/window/IWindow.h
    src/platform/window/GlfwWindow.h
    src/platform/window/GlfwWindow.cpp
)

if(WIN32)
    file(TO_NATIVE_PATH
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/editor/icons/application.ico"
        SENTWIN_ICON_NATIVE_PATH
    )
    string(REPLACE "\\" "\\\\" SENTWIN_ICON_PATH "${SENTWIN_ICON_NATIVE_PATH}")
    configure_file(
        src/platform/window/SenTwinEditor.rc.in
        "${CMAKE_CURRENT_BINARY_DIR}/SenTwinEditor.rc"
        @ONLY
    )
    list(APPEND SENTWIN_PLATFORM_SOURCES
        "${CMAKE_CURRENT_BINARY_DIR}/SenTwinEditor.rc"
    )
endif()

set(SENTWIN_RHI_SOURCES
    src/rhi/vulkan/VulkanViewDisplaySystem.cpp
    src/rhi/vulkan/VulkanLocalLightSystem.h
    src/rhi/vulkan/VulkanLocalLightSystem.cpp
    src/rhi/vulkan/VulkanEnvironmentSystem.cpp
    src/rhi/vulkan/ui/RuntimeUIRenderPass.h
    src/rhi/vulkan/ui/RuntimeUIRenderPass.cpp
    src/rhi/vulkan/preview/PreviewRenderTarget.h
    src/rhi/vulkan/preview/PreviewRenderTarget.cpp
    src/rhi/vulkan/preview/VulkanAssetPreviewRenderer.h
    src/rhi/vulkan/preview/VulkanAssetPreviewRenderer.cpp
    src/rhi/RhiRenderer.h
    src/rhi/null/NullRhiRenderer.h
    src/rhi/null/NullRhiRenderer.cpp
    src/rhi/vulkan/VulkanRhiRenderer.h
    src/rhi/vulkan/VulkanRhiRenderer.cpp
    src/rhi/vulkan/GpuBuffer.h
    src/rhi/vulkan/GpuBuffer.cpp
    src/rhi/vulkan/GpuPageAllocator.h
    src/rhi/vulkan/GpuPageAllocator.cpp
    src/rhi/vulkan/ChunkResidencyManager.h
    src/rhi/vulkan/ChunkResidencyManager.cpp
    src/rhi/vulkan/ChunkGpuUploadScheduler.h
    src/rhi/vulkan/ChunkGpuUploadScheduler.cpp
    src/rhi/vulkan/VulkanBufferPagePool.h
    src/rhi/vulkan/VulkanBufferPagePool.cpp
    src/rhi/vulkan/GpuUploadQueue.h
    src/rhi/vulkan/GpuUploadQueue.cpp
    src/rhi/vulkan/StagingBufferPool.h
    src/rhi/vulkan/StagingBufferPool.cpp
    src/rhi/vulkan/GpuMesh.h
    src/rhi/vulkan/GpuMesh.cpp
    src/rhi/vulkan/MeshletVisibility.h
    src/rhi/vulkan/MeshletVisibility.cpp
    src/rhi/vulkan/HiZOcclusionController.h
    src/rhi/vulkan/HiZOcclusionController.cpp
    src/rhi/vulkan/GpuMeshCache.h
    src/rhi/vulkan/GpuMeshCache.cpp
    src/rhi/vulkan/GpuTexture.h
    src/rhi/vulkan/GpuTexture.cpp
    src/rhi/vulkan/TextureResidencyManager.h
    src/rhi/vulkan/TextureResidencyManager.cpp
    src/rhi/vulkan/VulkanTextureSystem.h
    src/rhi/vulkan/VulkanTextureSystem.cpp
    src/rhi/vulkan/VulkanVisibilitySystem.h
    src/rhi/vulkan/VulkanVisibilitySystem.cpp
    src/rhi/vulkan/VulkanModelDrawPass.h
    src/rhi/vulkan/VulkanModelDrawPass.cpp
    src/rhi/vulkan/VulkanHiZPyramid.h
    src/rhi/vulkan/VulkanHiZPyramid.cpp
    src/rhi/vulkan/VulkanDirectionalShadowSystem.h
    src/rhi/vulkan/VulkanDirectionalShadowSystem.cpp
    src/rhi/vulkan/VulkanLocalShadowResources.cpp
    src/rhi/vulkan/VulkanSpotShadowDepthPass.cpp
    src/rhi/vulkan/SpotShadowGeometry.cpp
    src/rhi/vulkan/VulkanSpotShadowSystem.cpp
    src/rhi/vulkan/VulkanPointShadowSystem.cpp
    src/rhi/vulkan/VulkanDirectionalShadowDepthPass.h
    src/rhi/vulkan/VulkanDirectionalShadowDepthPass.cpp
)

add_library(SenTwinAssimpImporter STATIC
    src/assets/import/AssimpMeshImporter.h
    src/assets/import/AssimpMeshImporter.cpp
    src/assets/import/ModelImportService.h
    src/assets/import/ModelImportService.cpp
    src/assets/import/ModelTextureDependency.h
    src/assets/import/ModelTextureDependency.cpp
    src/assets/model/MeshOptimizer.h
    src/assets/model/MeshOptimizer.cpp
    src/assets/texture/TextureMipGenerator.h
    src/assets/texture/TextureMipGenerator.cpp
)
target_include_directories(SenTwinAssimpImporter PRIVATE ${STB_INCLUDE_DIR})
target_link_libraries(
    SenTwinAssimpImporter
    PRIVATE
        assimp::assimp
        glm::glm
        meshoptimizer::meshoptimizer
        nlohmann_json::nlohmann_json)

# Runtime-agnostic physics foundation. Jolt symbols stay in the backend TU;
# neither Scene nor Editor headers include Jolt.
add_library(SenTwinPhysics STATIC
    src/physics/PhysicsTypes.h
    src/physics/PhysicsTypes.cpp
    src/physics/PhysicsBodyHandle.h
    src/physics/PhysicsSettings.h
    src/physics/IPhysicsBackend.h
    src/physics/PhysicsScriptApi.h
    src/physics/PhysicsContactEvent.h
    src/physics/PhysicsContactTracker.h
    src/physics/PhysicsContactTracker.cpp
    src/physics/PhysicsWorld.h
      src/physics/PhysicsWorld.cpp
      src/physics/PhysicsRuntimeSession.h
      src/physics/PhysicsRuntimeSession.cpp
    src/physics/PhysicsSceneBuilder.h
    src/physics/PhysicsSceneBuilder.cpp
    src/physics/jolt/JoltPhysicsBackend.h
    src/physics/jolt/JoltPhysicsBackend.cpp)
target_include_directories(SenTwinPhysics PUBLIC src)
target_link_libraries(SenTwinPhysics PRIVATE Jolt::Jolt)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    list(REMOVE_ITEM SENTWIN_EDITOR_SOURCES
        src/build/PlayerDataBuilder.cpp src/build/PlayerBuildService.cpp)
    list(APPEND SENTWIN_EDITOR_SOURCES src/build/PlayerBuildServiceUnsupported.cpp)
endif()

add_executable(SenTwinEditor
    src/main.cpp
    tests/editor/ResourceMaintenanceAcceptance.cpp
    ${SENTWIN_CORE_SOURCES}
    ${SENTWIN_SHARED_RUNTIME_SOURCES}
    ${SENTWIN_EDITOR_SOURCES}
    ${SENTWIN_INPUT_SOURCES}
    ${SENTWIN_INPUT_ASSET_SOURCES}
    ${SENTWIN_ASSET_SOURCES}
    ${SENTWIN_SCENE_SOURCES}
    ${SENTWIN_RUNTIME_UI_SOURCES}
    ${SENTWIN_VULKAN_SOURCES}
    ${SENTWIN_PLATFORM_SOURCES}
    ${SENTWIN_RHI_SOURCES}
)
target_include_directories(SenTwinEditor PRIVATE ${STB_INCLUDE_DIR})
if(MSVC)
    set_source_files_properties(src/editor/EditorLayer.cpp PROPERTIES COMPILE_OPTIONS /bigobj)
endif()

# Standalone bootstrap: explicit source list, NOT the Editor/Core aggregate.
# Independent Player host: published Scene services, no Editor layer/bootstrap.
if(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 8 AND
   NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(ARM64|arm64|aarch64)$" AND
   NOT CMAKE_GENERATOR_PLATFORM MATCHES "[Aa][Rr][Mm]")
    add_library(SenTwinPlayerPackage STATIC
        src/player/PlayerManifest.h src/player/PlayerManifest.cpp
        src/assets/registry/AssetRegistryEntry.cpp)
    target_include_directories(SenTwinPlayerPackage PUBLIC src)
    target_link_libraries(SenTwinPlayerPackage PUBLIC nlohmann_json::nlohmann_json PRIVATE bcrypt)
    if(MSVC)
        target_compile_options(SenTwinPlayerPackage PRIVATE /utf-8)
    endif()
    target_link_libraries(SenTwinEditor PRIVATE SenTwinPlayerPackage)
    add_library(SenTwinPlayerStartup STATIC
        src/player/PlayerRuntimeContext.h src/player/PlayerRuntimeContext.cpp)
    target_include_directories(SenTwinPlayerStartup PUBLIC src)
    target_link_libraries(SenTwinPlayerStartup PUBLIC SenTwinPlayerPackage PRIVATE nlohmann_json::nlohmann_json)
    target_link_libraries(SenTwinEditor PRIVATE SenTwinPlayerStartup)
    set(SENTWIN_PLAYER_ASSET_SOURCES ${SENTWIN_ASSET_SOURCES})
    list(REMOVE_ITEM SENTWIN_PLAYER_ASSET_SOURCES src/assets/import/ModelImportTransaction.cpp)
    add_library(SenTwinPlayerSceneServices STATIC
        src/player/PlayerSceneSession.cpp
        src/assets/input/InputActionAssetSerializer.cpp
        src/core/ProjectContext.cpp src/core/Log.cpp src/Camera.cpp src/PrimitiveMeshFactory.cpp
        ${SENTWIN_PLAYER_ASSET_SOURCES} ${SENTWIN_SCENE_SOURCES} ${SENTWIN_SHARED_RUNTIME_SOURCES}
        ${SENTWIN_RUNTIME_UI_SOURCES} ${SENTWIN_INPUT_SOURCES}
        src/rhi/vulkan/GpuBuffer.cpp src/rhi/vulkan/GpuMesh.cpp
        src/rhi/vulkan/GpuPageAllocator.cpp src/rhi/vulkan/GpuUploadQueue.cpp
        src/rhi/vulkan/StagingBufferPool.cpp src/rhi/vulkan/VulkanBufferPagePool.cpp
        src/VulkanBufferUtils.cpp src/VulkanMesh.cpp)
    target_include_directories(SenTwinPlayerSceneServices PUBLIC src PRIVATE ${STB_INCLUDE_DIR})
    target_link_libraries(SenTwinPlayerSceneServices PUBLIC SenTwinPlayerStartup SenTwinPhysics SenTwinDotNetHost
        SenTwinTextEditing
        Vulkan::Vulkan glfw glm::glm spdlog::spdlog_header_only fmt::fmt-header-only nlohmann_json::nlohmann_json
        Threads::Threads shell32 ole32 bcrypt)
    # Offline Editor/tool import only. Player consumes cooked EnvironmentAsset
    # and Texture Artifacts, never the importer or its background tasks.
    add_library(SenTwinEnvironmentImporter STATIC src/assets/environment/EnvironmentImportJob.cpp)
    target_link_libraries(SenTwinEnvironmentImporter PUBLIC SenTwinPlayerSceneServices)
    add_executable(SenTwinEnvironmentCompiler tools/EnvironmentCompiler.cpp src/core/ProjectLoader.cpp src/core/ProjectDescriptor.cpp)
    target_link_libraries(SenTwinEnvironmentCompiler PRIVATE SenTwinEnvironmentImporter)
    if(MSVC)
        target_compile_options(SenTwinEnvironmentImporter PRIVATE /utf-8)
        target_compile_options(SenTwinEnvironmentCompiler PRIVATE /utf-8)
    endif()
    if(BUILD_TESTING)
        # Explicit diagnostic only; not part of product/all builds or CTest.
        add_executable(SenTwinEnvironmentMeasurements EXCLUDE_FROM_ALL tests/assets/EnvironmentMeasurements.cpp)
        target_link_libraries(SenTwinEnvironmentMeasurements PRIVATE SenTwinEnvironmentImporter psapi)
        if(MSVC)
            target_compile_options(SenTwinEnvironmentMeasurements PRIVATE /utf-8)
        endif()
        add_executable(SenTwinEnvironmentTests tests/assets/EnvironmentTests.cpp
            src/build/PlayerDependencyCollector.cpp src/build/PlayerDataBuilder.cpp)
        target_link_libraries(SenTwinEnvironmentTests PRIVATE SenTwinEnvironmentImporter)
        target_compile_definitions(SenTwinEnvironmentTests PRIVATE
            SENTWIN_ENV_SHADER_ROOT="${SHADER_BINARY_DIR}" SENTWIN_ENV_FONT="${CMAKE_SOURCE_DIR}/assets/editor/fonts/Inter-Regular.otf")
        add_dependencies(SenTwinEnvironmentTests CompileShaders)
        if(MSVC)
            target_compile_options(SenTwinEnvironmentTests PRIVATE /utf-8)
        endif()
        add_test(NAME SenTwinEnvironmentTests COMMAND SenTwinEnvironmentTests)
        add_executable(SenTwinPbrWorkflowTests tests/editor/PbrWorkflowTests.cpp
            src/editor/EnvironmentImportCoordinator.cpp src/editor/MaterialAssetEditCoordinator.cpp)
        target_link_libraries(SenTwinPbrWorkflowTests PRIVATE SenTwinEnvironmentImporter)
        if(MSVC)
            target_compile_options(SenTwinPbrWorkflowTests PRIVATE /utf-8)
        endif()
        add_test(NAME SenTwinPbrWorkflowTests COMMAND SenTwinPbrWorkflowTests)
        set_tests_properties(SenTwinPbrWorkflowTests PROPERTIES TIMEOUT 120)
        set_tests_properties(SenTwinEnvironmentTests PROPERTIES TIMEOUT 120)
    endif()
    add_executable(SenTwinPlayer
        src/player/PlayerMain.cpp src/player/PlayerClearWindow.h src/player/PlayerClearWindow.cpp
        src/player/PlayerSceneWindow.cpp)
    # Same scene streaming/LOD/Chunk/Hi-Z/Shadow/UI implementation, with the
    # Editor host partition compiled out. No ImGui or EditorLayer link.
    set(SENTWIN_PLAYER_RENDER_SOURCES ${SENTWIN_RHI_SOURCES})
    list(FILTER SENTWIN_PLAYER_RENDER_SOURCES EXCLUDE REGEX "/preview/|/null/|VulkanRhiRenderer|GpuBuffer|GpuMesh\\.|GpuPageAllocator|GpuUploadQueue|StagingBufferPool|VulkanBufferPagePool")
    add_library(SenTwinPlayerRenderer STATIC ${SENTWIN_PLAYER_RENDER_SOURCES}
        src/rhi/vulkan/VulkanSelectionOutline.cpp
        src/VulkanRenderer.cpp src/VulkanOffscreenRenderTarget.cpp src/VulkanContext.cpp src/VulkanSwapchain.cpp
        src/platform/window/GlfwWindow.cpp src/editor/EditorCamera.cpp src/player/PlayerVulkanPresentation.cpp)
    target_compile_definitions(SenTwinPlayerRenderer PUBLIC SENTWIN_STANDALONE_RENDERER=1)
    target_include_directories(SenTwinPlayerRenderer PUBLIC src)
    target_link_libraries(SenTwinPlayerRenderer PUBLIC SenTwinPlayerSceneServices)
    if(MSVC)
        target_compile_options(SenTwinPlayerRenderer PRIVATE /utf-8)
    endif()
    target_link_libraries(SenTwinPlayer PRIVATE SenTwinPlayerRenderer)
    target_include_directories(SenTwinPlayer PRIVATE src)
    target_link_libraries(SenTwinPlayer PRIVATE SenTwinPlayerSceneServices delayimp)
    set_target_properties(SenTwinPlayer PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/Player/$<CONFIG>"
        VS_DEBUGGER_WORKING_DIRECTORY "$<TARGET_FILE_DIR:SenTwinPlayer>")
    if(MSVC)
        target_compile_options(SenTwinPlayer PRIVATE /utf-8)
        target_compile_options(SenTwinPlayerStartup PRIVATE /utf-8)
        target_link_options(SenTwinPlayer PRIVATE /DELAYLOAD:glfw3.dll /DELAYLOAD:vulkan-1.dll
            /DELAYLOAD:nethost.dll)
    endif()
    configure_file(cmake/PlayerManifest.json.in "${CMAKE_CURRENT_BINARY_DIR}/PlayerManifest.ClearOnly.json" @ONLY)
    get_filename_component(SENTWIN_PLAYER_VULKAN_LIB_DIR "${Vulkan_LIBRARY}" DIRECTORY)
    find_file(SENTWIN_PLAYER_VULKAN_LOADER NAMES vulkan-1.dll
        HINTS "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin"
            "$ENV{VULKAN_SDK}/Bin" "${SENTWIN_PLAYER_VULKAN_LIB_DIR}/../Bin"
        NO_DEFAULT_PATH REQUIRED)
    foreach(_player_license IN ITEMS glfw3 spdlog fmt vulkan-loader joltphysics)
        set(_license_file "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/${_player_license}/copyright")
        if(NOT EXISTS "${_license_file}")
            message(FATAL_ERROR "Player runtime license notice is missing: ${_license_file}")
        endif()
    endforeach()
    add_dependencies(SenTwinPlayer CompileShaders)
    add_custom_command(TARGET SenTwinPlayer POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:SenTwinPlayer>/Data/Shaders"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_BINARY_DIR}/PlayerManifest.ClearOnly.json"
            "$<TARGET_FILE_DIR:SenTwinPlayer>/PlayerManifest.json"
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${SHADER_BINARY_DIR}"
            "$<TARGET_FILE_DIR:SenTwinPlayer>/Data/Shaders"
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:SenTwinPlayer>/Data/Fonts"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/assets/editor/fonts/Inter-Regular.otf"
            "${CMAKE_CURRENT_SOURCE_DIR}/assets/hub/fonts/SourceHanSansSC-Medium.otf"
            "$<TARGET_FILE_DIR:SenTwinPlayer>/Data/Fonts"
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:SenTwinPlayer>/Data/Licenses"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/assets/hub/fonts/SourceHanSans-OFL.txt"
            "$<TARGET_FILE_DIR:SenTwinPlayer>/Data/Licenses"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/assets/editor/fonts/Inter-OFL.txt"
            "$<TARGET_FILE_DIR:SenTwinPlayer>/Data/Licenses/Inter-OFL.txt"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${SENTWIN_DEVELOPMENT_DOTNET_ROOT}/LICENSE.txt"
            "$<TARGET_FILE_DIR:SenTwinPlayer>/Data/Licenses/dotnet-LICENSE.txt"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${SENTWIN_DEVELOPMENT_DOTNET_ROOT}/ThirdPartyNotices.txt"
            "$<TARGET_FILE_DIR:SenTwinPlayer>/Data/Licenses/dotnet-ThirdPartyNotices.txt"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/glfw3/copyright"
            "$<TARGET_FILE_DIR:SenTwinPlayer>/Data/Licenses/glfw3.txt"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/spdlog/copyright"
            "$<TARGET_FILE_DIR:SenTwinPlayer>/Data/Licenses/spdlog.txt"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/fmt/copyright"
            "$<TARGET_FILE_DIR:SenTwinPlayer>/Data/Licenses/fmt.txt"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/vulkan-loader/copyright"
            "$<TARGET_FILE_DIR:SenTwinPlayer>/Data/Licenses/vulkan-loader.txt"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/joltphysics/copyright"
            "$<TARGET_FILE_DIR:SenTwinPlayer>/Data/Licenses/Jolt-MIT.txt"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${sentwin_utf8proc_SOURCE_DIR}/LICENSE.md"
            "$<TARGET_FILE_DIR:SenTwinPlayer>/Data/Licenses/utf8proc-LICENSE.md"
        # vcpkg applocal does not stage delay imports; copy them explicitly.
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:glfw>"
            "$<TARGET_FILE:spdlog::spdlog>" "$<TARGET_FILE:fmt::fmt>" "${SENTWIN_PLAYER_VULKAN_LOADER}"
            "${SENTWIN_DOTNET_HOST_NATIVE_DIR}/${SENTWIN_NETHOST_RUNTIME_FILENAME}"
            "$<TARGET_FILE_DIR:SenTwinPlayer>"
        COMMENT "Staging standalone Player ClearOnly metadata and compiled shaders" VERBATIM)
    if(BUILD_TESTING)
        add_executable(SenTwinPlayerSceneSwitchTests tests/player/PlayerSceneSwitchTests.cpp)
        target_link_libraries(SenTwinPlayerSceneSwitchTests PRIVATE SenTwinPlayerSceneServices)
        add_test(NAME SenTwinPlayerSceneSwitchTests COMMAND SenTwinPlayerSceneSwitchTests)
        set_tests_properties(SenTwinPlayerSceneSwitchTests PROPERTIES TIMEOUT 60)
        add_executable(SenTwinPlayerSceneSwitchValidationTests tests/player/PlayerSceneSwitchValidationTests.cpp)
        target_link_libraries(SenTwinPlayerSceneSwitchValidationTests PRIVATE SenTwinPlayerRenderer)
        target_compile_definitions(SenTwinPlayerSceneSwitchValidationTests PRIVATE
            SENTWIN_SWITCH_SHADER_ROOT="${SHADER_BINARY_DIR}" SENTWIN_SWITCH_FONT_ROOT="${CMAKE_SOURCE_DIR}/assets/editor/fonts")
        add_dependencies(SenTwinPlayerSceneSwitchValidationTests CompileShaders)
        add_test(NAME SenTwinPlayerSceneSwitchValidationTests COMMAND SenTwinPlayerSceneSwitchValidationTests)
        set_tests_properties(SenTwinPlayerSceneSwitchValidationTests PROPERTIES TIMEOUT 120 RUN_SERIAL TRUE)
        add_executable(SenTwinPlayerScenePreparationTests tests/player/PlayerScenePreparationTests.cpp)
        target_link_libraries(SenTwinPlayerScenePreparationTests PRIVATE SenTwinPlayerSceneServices)
        add_test(NAME SenTwinPlayerScenePreparationTests COMMAND SenTwinPlayerScenePreparationTests)
        set_tests_properties(SenTwinPlayerScenePreparationTests PROPERTIES TIMEOUT 60)
        add_executable(SenTwinPlayerSceneSessionTests tests/player/PlayerSceneSessionTests.cpp)
        target_link_libraries(SenTwinPlayerSceneSessionTests PRIVATE SenTwinPlayerSceneServices)
        add_test(NAME SenTwinPlayerSceneSessionTests COMMAND SenTwinPlayerSceneSessionTests)
        set_tests_properties(SenTwinPlayerSceneSessionTests PROPERTIES TIMEOUT 60)
        if(SENTWIN_DOTNET_EXECUTABLE)
            add_dependencies(SenTwinPlayerSceneSessionTests SenTwinManaged)
            target_compile_definitions(SenTwinPlayerSceneSessionTests PRIVATE
                SENTWIN_PLAYER_TEST_DOTNET="${SENTWIN_DOTNET_EXECUTABLE}"
                SENTWIN_PLAYER_TEST_COMPILER="${CMAKE_SOURCE_DIR}/tools/SenTwin.ScriptCompiler/bin/$<CONFIG>/net10.0/SenTwin.ScriptCompiler.dll"
                SENTWIN_PLAYER_TEST_MANAGED="${CMAKE_SOURCE_DIR}/managed/SenTwin.ScriptHost/bin/$<CONFIG>/net10.0"
                SENTWIN_PLAYER_TEST_RUNTIME="${SENTWIN_DOTNET_RUNTIME_SOURCE_DIR}"
                SENTWIN_PLAYER_TEST_FXR="${SENTWIN_DOTNET_HOSTFXR_SOURCE_DIR}"
                SENTWIN_PLAYER_TEST_RUNTIME_VERSION="${SENTWIN_DOTNET_RUNTIME_VERSION}")
            add_test(NAME SenTwinPlayerManagedLifecycleTests COMMAND SenTwinPlayerSceneSessionTests --managed)
            set_tests_properties(SenTwinPlayerManagedLifecycleTests PROPERTIES TIMEOUT 120)
        endif()
        add_executable(SenTwinPlayerDependencyCollectorTests
            tests/build/PlayerDependencyCollectorTests.cpp src/build/PlayerDependencyCollector.cpp)
        target_link_libraries(SenTwinPlayerDependencyCollectorTests PRIVATE SenTwinPlayerSceneServices)
        if(MSVC)
            target_compile_options(SenTwinPlayerDependencyCollectorTests PRIVATE /utf-8)
        endif()
        add_test(NAME SenTwinPlayerDependencyCollectorTests COMMAND SenTwinPlayerDependencyCollectorTests)
        set_tests_properties(SenTwinPlayerDependencyCollectorTests PROPERTIES TIMEOUT 60)
        if(SENTWIN_DOTNET_EXECUTABLE)
            add_executable(SenTwinPlayerDataBuilderTests
                tests/build/PlayerDataBuilderTests.cpp src/build/PlayerDataBuilder.cpp src/build/PlayerDependencyCollector.cpp)
            target_link_libraries(SenTwinPlayerDataBuilderTests PRIVATE SenTwinPlayerSceneServices)
            target_compile_options(SenTwinPlayerDataBuilderTests PRIVATE /utf-8)
            add_dependencies(SenTwinPlayerDataBuilderTests SenTwinManaged)
            add_test(NAME SenTwinPlayerDataBuilderTests COMMAND SenTwinPlayerDataBuilderTests
                "${SENTWIN_DOTNET_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/SenTwin.ScriptCompiler/bin/$<CONFIG>/net10.0/SenTwin.ScriptCompiler.dll"
                "${CMAKE_CURRENT_SOURCE_DIR}/managed/SenTwin.ScriptCore/bin/$<CONFIG>/net10.0/SenTwin.ScriptCore.dll")
            set_tests_properties(SenTwinPlayerDataBuilderTests PROPERTIES TIMEOUT 90)
        endif()
        add_executable(SenTwinPlayerStartupTests tests/player/PlayerStartupTests.cpp)
        add_executable(SenTwinPlayerBuildServiceTests
            tests/build/PlayerBuildServiceTests.cpp src/build/PlayerBuildService.cpp
            src/build/PlayerBuildPreflight.cpp src/build/PlayerDependencyCollector.cpp src/build/PlayerDataBuilder.cpp
            src/assets/import/ModelImportTransaction.cpp
            src/core/BuildSettingsService.cpp src/core/ProjectDescriptor.cpp)
        target_link_libraries(SenTwinPlayerBuildServiceTests PRIVATE SenTwinPlayerSceneServices SenTwinAssimpImporter SenTwinEnvironmentImporter)
        target_compile_options(SenTwinPlayerBuildServiceTests PRIVATE /utf-8)
        target_compile_definitions(SenTwinPlayerBuildServiceTests PRIVATE
            SENTWIN_LOCAL_LIGHT_DOTNET_ROOT="${SENTWIN_DEVELOPMENT_DOTNET_ROOT}"
            SENTWIN_LOCAL_LIGHT_DOTNET_VERSION="${SENTWIN_DOTNET_RUNTIME_VERSION}")
        add_test(NAME SenTwinPlayerBuildServiceTests COMMAND SenTwinPlayerBuildServiceTests)
        add_executable(SenTwinResourceMaintenanceBaselineTests
            tests/editor/ResourceMaintenanceBaselineTests.cpp
            src/rhi/vulkan/GpuMeshCache.cpp src/rhi/vulkan/TextureResidencyManager.cpp
            src/rhi/vulkan/VulkanVisibilitySystem.cpp src/rhi/vulkan/ChunkResidencyManager.cpp
            src/rhi/vulkan/MeshletVisibility.cpp src/rhi/vulkan/HiZOcclusionController.cpp)
        target_link_libraries(SenTwinResourceMaintenanceBaselineTests PRIVATE SenTwinPlayerSceneServices)
        target_compile_options(SenTwinResourceMaintenanceBaselineTests PRIVATE /utf-8)
        add_test(NAME SenTwinResourceMaintenanceBaselineTests COMMAND SenTwinResourceMaintenanceBaselineTests)
        set_tests_properties(SenTwinResourceMaintenanceBaselineTests PROPERTIES TIMEOUT 60)
        add_executable(SenTwinRegistryStartupTests tests/assets/RegistryStartupTests.cpp)
        add_executable(SenTwinResourceAcceptanceFixture tests/editor/ResourceAcceptanceFixture.cpp)
        target_include_directories(SenTwinResourceAcceptanceFixture PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
        target_link_libraries(SenTwinResourceAcceptanceFixture PRIVATE SenTwinPlayerSceneServices)
        target_compile_options(SenTwinResourceAcceptanceFixture PRIVATE /utf-8)
        target_include_directories(SenTwinRegistryStartupTests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
        target_link_libraries(SenTwinRegistryStartupTests PRIVATE SenTwinPlayerSceneServices)
        target_compile_options(SenTwinRegistryStartupTests PRIVATE /utf-8)
        add_test(NAME SenTwinRegistryStartupTests COMMAND SenTwinRegistryStartupTests)
        set_tests_properties(SenTwinRegistryStartupTests PROPERTIES TIMEOUT 90)
        add_executable(SenTwinTextureMaintenanceValidationTests
            tests/rhi/TextureMaintenanceValidationTests.cpp
            src/rhi/vulkan/VulkanTextureSystem.cpp src/rhi/vulkan/TextureResidencyManager.cpp
            src/rhi/vulkan/GpuTexture.cpp)
        target_link_libraries(SenTwinTextureMaintenanceValidationTests PRIVATE SenTwinPlayerSceneServices)
        target_compile_options(SenTwinTextureMaintenanceValidationTests PRIVATE /utf-8)
        add_test(NAME SenTwinTextureMaintenanceValidationTests COMMAND SenTwinTextureMaintenanceValidationTests)
        set_tests_properties(SenTwinTextureMaintenanceValidationTests PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
        if(SENTWIN_DOTNET_EXECUTABLE)
            add_executable(SenTwinMaterialPlayerPublicationTests
                tests/build/MaterialWorkflowPublicationTests.cpp
                src/editor/MaterialAssetCreationService.cpp src/editor/MaterialAssetEditCoordinator.cpp
                src/assets/import/ModelImportTransaction.cpp
                src/build/PlayerBuildService.cpp src/build/PlayerBuildPreflight.cpp
                src/build/PlayerDependencyCollector.cpp src/build/PlayerDataBuilder.cpp
                src/core/BuildSettingsService.cpp src/core/ProjectDescriptor.cpp)
            target_link_libraries(SenTwinMaterialPlayerPublicationTests PRIVATE SenTwinPlayerSceneServices SenTwinAssimpImporter)
            target_compile_options(SenTwinMaterialPlayerPublicationTests PRIVATE /utf-8)
            target_compile_definitions(SenTwinMaterialPlayerPublicationTests PRIVATE
                SENTWIN_MATERIAL_DOTNET_VERSION="${SENTWIN_DOTNET_RUNTIME_VERSION}")
            add_dependencies(SenTwinMaterialPlayerPublicationTests SenTwinPlayer SenTwinManagedDistribution)
            add_test(NAME SenTwinMaterialPlayerPublicationTests COMMAND SenTwinMaterialPlayerPublicationTests
                "${CMAKE_BINARY_DIR}" "$<TARGET_FILE_DIR:SenTwinPlayer>"
                "${CMAKE_BINARY_DIR}/managed-package/$<CONFIG>" "${SENTWIN_DEVELOPMENT_DOTNET_ROOT}")
            set_tests_properties(SenTwinMaterialPlayerPublicationTests PROPERTIES TIMEOUT 240)
        endif()
        if(SENTWIN_DOTNET_EXECUTABLE)
        add_executable(SenTwinMockAccountPackageTests tests/build/MockAccountPackageTests.cpp
            src/build/PlayerBuildService.cpp src/build/PlayerBuildPreflight.cpp src/build/PlayerDependencyCollector.cpp src/build/PlayerDataBuilder.cpp
            src/core/BuildSettingsService.cpp src/core/ProjectDescriptor.cpp)
        target_link_libraries(SenTwinMockAccountPackageTests PRIVATE SenTwinPlayerSceneServices)
        target_compile_options(SenTwinMockAccountPackageTests PRIVATE /utf-8)
        target_compile_definitions(SenTwinMockAccountPackageTests PRIVATE
            SENTWIN_MOCK_DOTNET_ROOT="${SENTWIN_DEVELOPMENT_DOTNET_ROOT}"
            SENTWIN_MOCK_DOTNET_VERSION="${SENTWIN_DOTNET_RUNTIME_VERSION}")
        add_dependencies(SenTwinMockAccountPackageTests SenTwinPlayer SenTwinManaged)
        add_test(NAME SenTwinMockAccountDemoTests COMMAND "${CMAKE_COMMAND}"
            -DSOURCE_ROOT=${CMAKE_SOURCE_DIR} -DBUILD_ROOT=${CMAKE_BINARY_DIR}
            -DDOTNET=${SENTWIN_DOTNET_EXECUTABLE}
            -DCOMPILER=${CMAKE_SOURCE_DIR}/tools/SenTwin.ScriptCompiler/bin/$<CONFIG>/net10.0/SenTwin.ScriptCompiler.dll
            -DSCRIPT_CORE=${CMAKE_SOURCE_DIR}/managed/SenTwin.ScriptCore/bin/$<CONFIG>/net10.0/SenTwin.ScriptCore.dll
            -DVALIDATOR=$<TARGET_FILE:SenTwinMockAccountPackageTests>
            -P "${CMAKE_SOURCE_DIR}/tests/build/RunMockAccountDemo.cmake")
        set_tests_properties(SenTwinMockAccountDemoTests PROPERTIES TIMEOUT 190)
        add_executable(SenTwinSceneSwitchPackageTests tests/build/SceneSwitchPackageTests.cpp
            src/build/PlayerBuildService.cpp src/build/PlayerBuildPreflight.cpp src/build/PlayerDependencyCollector.cpp src/build/PlayerDataBuilder.cpp
            src/core/BuildSettingsService.cpp src/core/ProjectDescriptor.cpp)
        target_link_libraries(SenTwinSceneSwitchPackageTests PRIVATE SenTwinPlayerSceneServices)
        target_compile_options(SenTwinSceneSwitchPackageTests PRIVATE /utf-8)
        target_compile_definitions(SenTwinSceneSwitchPackageTests PRIVATE
            SENTWIN_SAMPLE_DOTNET_ROOT="${SENTWIN_DEVELOPMENT_DOTNET_ROOT}"
            SENTWIN_SAMPLE_DOTNET_VERSION="${SENTWIN_DOTNET_RUNTIME_VERSION}")
        add_dependencies(SenTwinSceneSwitchPackageTests SenTwinPlayer SenTwinManaged)
        add_test(NAME SenTwinSceneSwitchPlayerPublicationTests COMMAND "${CMAKE_COMMAND}"
            -DSOURCE_ROOT=${CMAKE_SOURCE_DIR} -DBUILD_ROOT=${CMAKE_BINARY_DIR}
            -DDOTNET=${SENTWIN_DOTNET_EXECUTABLE}
            -DCOMPILER=${CMAKE_SOURCE_DIR}/tools/SenTwin.ScriptCompiler/bin/$<CONFIG>/net10.0/SenTwin.ScriptCompiler.dll
            -DSCRIPT_CORE=${CMAKE_SOURCE_DIR}/managed/SenTwin.ScriptCore/bin/$<CONFIG>/net10.0/SenTwin.ScriptCore.dll
            -DVALIDATOR=$<TARGET_FILE:SenTwinSceneSwitchPackageTests>
            -P "${CMAKE_SOURCE_DIR}/tests/build/RunSceneSwitchDemo.cmake")
        set_tests_properties(SenTwinSceneSwitchPlayerPublicationTests PROPERTIES TIMEOUT 300 RUN_SERIAL TRUE)
        add_test(NAME SenTwinWorldCanvasPlayerPublicationTests COMMAND "${CMAKE_COMMAND}"
            -DSOURCE_ROOT=${CMAKE_SOURCE_DIR} -DBUILD_ROOT=${CMAKE_BINARY_DIR}
            -DDOTNET=${SENTWIN_DOTNET_EXECUTABLE}
            -DCOMPILER=${CMAKE_SOURCE_DIR}/tools/SenTwin.ScriptCompiler/bin/$<CONFIG>/net10.0/SenTwin.ScriptCompiler.dll
            -DSCRIPT_CORE=${CMAKE_SOURCE_DIR}/managed/SenTwin.ScriptCore/bin/$<CONFIG>/net10.0/SenTwin.ScriptCore.dll
            -DVALIDATOR=$<TARGET_FILE:SenTwinMockAccountPackageTests>
            -DWORLD_UI_VALIDATOR=$<TARGET_FILE:SenTwinRuntimeUIRotationValidationTests>
            -P "${CMAKE_SOURCE_DIR}/tests/build/RunMockAccountDemo.cmake")
        set_tests_properties(SenTwinWorldCanvasPlayerPublicationTests PROPERTIES TIMEOUT 240)
        endif()
        set_tests_properties(SenTwinPlayerBuildServiceTests PROPERTIES TIMEOUT 90)
        add_executable(SenTwinBuildSettingsBuildControllerTests
            tests/editor/BuildSettingsBuildControllerTests.cpp
            src/editor/BuildSettingsBuildController.cpp
            src/build/PlayerBuildService.cpp src/build/PlayerBuildPreflight.cpp
            src/build/PlayerDependencyCollector.cpp src/build/PlayerDataBuilder.cpp
            src/core/BuildSettingsService.cpp src/core/ProjectDescriptor.cpp)
        target_link_libraries(SenTwinBuildSettingsBuildControllerTests PRIVATE SenTwinPlayerSceneServices)
        target_compile_options(SenTwinBuildSettingsBuildControllerTests PRIVATE /utf-8)
        add_test(NAME SenTwinBuildSettingsBuildControllerTests COMMAND SenTwinBuildSettingsBuildControllerTests)
        set_tests_properties(SenTwinBuildSettingsBuildControllerTests PROPERTIES TIMEOUT 30)
        target_link_libraries(SenTwinPlayerStartupTests PRIVATE SenTwinPlayerStartup nlohmann_json::nlohmann_json)
        if(MSVC)
            target_compile_options(SenTwinPlayerStartupTests PRIVATE /utf-8)
        endif()
        add_test(NAME SenTwinPlayerStartupTests COMMAND SenTwinPlayerStartupTests)
        add_test(NAME SenTwinPlayerHelp COMMAND SenTwinPlayer --help)
        add_test(NAME SenTwinPlayerVersion COMMAND SenTwinPlayer --version)
        set_tests_properties(SenTwinPlayerHelp SenTwinPlayerVersion PROPERTIES
            WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" TIMEOUT 10)
        add_test(NAME SenTwinPlayerInvalidArguments COMMAND SenTwinPlayer --not-an-option)
        set_tests_properties(SenTwinPlayerInvalidArguments PROPERTIES WILL_FAIL TRUE TIMEOUT 10)
        add_test(NAME SenTwinPlayerMissingPackage
            COMMAND ${CMAKE_COMMAND} "-DPLAYER=$<TARGET_FILE:SenTwinPlayer>"
                "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/player-startup-process-tests/$<CONFIG>"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/player/PlayerStartupProcessTests.cmake")
        set_tests_properties(SenTwinPlayerMissingPackage PROPERTIES TIMEOUT 20)
    endif()
endif()

# Build-only CPU precomputation: no Vulkan, Editor or Player host dependency.
set(SENTWIN_ENVIRONMENT_ARTIFACT_SOURCES
    src/assets/artifact/ModelArtifact.cpp src/assets/artifact/ArtifactHeader.cpp
    src/assets/environment/EnvironmentAsset.cpp src/assets/core/AssetBounds.cpp
    src/assets/model/MeshVertexStreams.cpp src/assets/model/ModelMeshAsset.cpp src/assets/model/ModelAsset.cpp
    src/assets/texture/TextureAsset.cpp src/assets/material/CpuMaterialAsset.cpp src/assets/registry/AssetRegistryEntry.cpp)
add_executable(SenTwinPreviewEnvironmentBuilder tools/BuildPreviewEnvironment.cpp ${SENTWIN_ENVIRONMENT_ARTIFACT_SOURCES})
target_include_directories(SenTwinPreviewEnvironmentBuilder PRIVATE src)
target_link_libraries(SenTwinPreviewEnvironmentBuilder PRIVATE glm::glm nlohmann_json::nlohmann_json)
set(SENTWIN_PREVIEW_ENVIRONMENT_DIR "${CMAKE_CURRENT_BINARY_DIR}/environment-preview")
add_custom_command(OUTPUT "${SENTWIN_PREVIEW_ENVIRONMENT_DIR}/brdf.texture"
    "${SENTWIN_PREVIEW_ENVIRONMENT_DIR}/radiance.texture" "${SENTWIN_PREVIEW_ENVIRONMENT_DIR}/diffuse.texture" "${SENTWIN_PREVIEW_ENVIRONMENT_DIR}/specular.texture"
    COMMAND $<TARGET_FILE:SenTwinPreviewEnvironmentBuilder> "${SENTWIN_PREVIEW_ENVIRONMENT_DIR}"
    DEPENDS SenTwinPreviewEnvironmentBuilder VERBATIM)
add_custom_target(SenTwinPreviewEnvironment DEPENDS "${SENTWIN_PREVIEW_ENVIRONMENT_DIR}/brdf.texture")
add_dependencies(SenTwinEditor SenTwinPreviewEnvironment)
add_custom_command(TARGET SenTwinEditor POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_directory
    "${SENTWIN_PREVIEW_ENVIRONMENT_DIR}" "$<TARGET_FILE_DIR:SenTwinEditor>/assets/editor/builtin/environment-preview")
install(DIRECTORY "${SENTWIN_PREVIEW_ENVIRONMENT_DIR}/" DESTINATION "Editors/${PROJECT_VERSION}/assets/editor/builtin/environment-preview" COMPONENT Editor)

set(SENTWIN_HUB_CORE_SOURCES
    src/core/Log.h
    src/core/Log.cpp
    src/core/Utf8Path.h
    src/core/EditorRuntimeContext.h
    src/core/EditorRuntimeContext.cpp
    src/core/ProjectContext.h
    src/core/ProjectContext.cpp
    src/core/ProjectDescriptor.h
    src/core/ProjectDescriptor.cpp
    src/core/EngineVersionCompatibility.h
    src/core/ProjectLoader.h
    src/core/ProjectLoader.cpp
    src/core/ProjectCreationService.h
    src/core/ProjectCreationService.cpp
    src/core/EditorUserDataContext.h
    src/core/EditorUserDataContext.cpp
    src/core/HubUserDataContext.h
    src/core/HubUserDataContext.cpp
    src/core/RecentProjectsStore.h
    src/core/RecentProjectsStore.cpp
)

add_executable(SenTwinHub
    src/hub/main.cpp
    src/hub/HubRuntimeContext.h
    src/hub/HubRuntimeContext.cpp
    src/hub/EditorInstallation.h
    src/hub/EditorInstallation.cpp
    src/hub/EditorInstallationRegistry.h
    src/hub/EditorInstallationRegistry.cpp
    src/hub/EditorInstallationScanner.h
    src/hub/EditorInstallationScanner.cpp
    src/hub/EditorManifest.h
    src/hub/EditorManifest.cpp
    src/hub/EditorDistributionPackage.h
    src/hub/EditorDistributionPackage.cpp
    src/hub/EditorInstallationService.h
    src/hub/EditorInstallationService.cpp
    src/hub/EditorVersionResolver.h
    src/hub/EditorVersionResolver.cpp
    src/hub/EditorUninstallService.h
    src/hub/EditorUninstallService.cpp
    src/hub/ProjectTemplateCatalog.h
    src/hub/ProjectTemplateCatalog.cpp
    src/hub/HubApplication.h
    src/hub/HubApplication.cpp
    src/core/EditorStartupProgress.cpp
    src/hub/HubProjectViewModel.h
    src/hub/HubProjectViewModel.cpp
    src/hub/HubProjectController.h
    src/hub/HubProjectController.cpp
    src/hub/ProjectValidationJob.h
    src/hub/ProjectValidationJob.cpp
    src/hub/ProjectCreationJob.h
    src/hub/ProjectCreationJob.cpp
    src/hub/OpenExistingProjectJob.h
    src/hub/OpenExistingProjectJob.cpp
    src/hub/EditorLaunchService.h
    src/hub/EditorLaunchService.cpp
    src/hub/HubTaskQueue.h
    src/hub/HubTaskQueue.cpp
    src/hub/HubErrorPresenter.h
    src/hub/HubErrorPresenter.cpp
    src/hub/HubTheme.h
    src/hub/HubTheme.cpp
    src/hub/HubWindowChrome.cpp
    src/hub/HubWidgets.h
    src/hub/HubWidgets.cpp
    src/hub/HubProjectCard.cpp
    src/hub/HubCreateProjectForm.cpp
    src/hub/HubInstallsPage.cpp
    src/hub/HubSettingsPage.cpp
    src/hub/HubLocalization.h
    src/hub/HubLocalization.cpp
    src/hub/HubPlatform.h
    src/hub/HubPlatform.cpp
    src/hub/HubStartupWindow.cpp
    src/hub/HubPlatformShell.h
    src/hub/HubPlatformShell.cpp
    ${SENTWIN_HUB_CORE_SOURCES}
    src/platform/window/IWindow.h
    src/platform/window/GlfwWindow.h
    src/platform/window/GlfwWindow.cpp
    src/input/InputDeviceState.cpp
    src/input/GlfwInputKeyMap.cpp
    src/input/GLFWPlatformInputBackend.cpp
    src/input/WindowsTextInput.cpp
)

target_link_libraries(SenTwinHub
    PRIVATE
        Threads::Threads
        glfw
        OpenGL::GL
        spdlog::spdlog
        imgui::imgui
        nlohmann_json::nlohmann_json
        $<IF:$<TARGET_EXISTS:MINIZIP::minizip>,MINIZIP::minizip,MINIZIP::minizipstatic>
)
if(WIN32)
    target_link_libraries(SenTwinHub PRIVATE bcrypt comdlg32 shell32 gdiplus)
endif()
target_include_directories(SenTwinHub PRIVATE ${STB_INCLUDE_DIR})

target_compile_definitions(SenTwinHub
    PRIVATE
        $<$<OR:$<CONFIG:Debug>,$<CONFIG:Release>>:SENTWIN_DEVELOPMENT_ROOT="${CMAKE_SOURCE_DIR}">
        $<$<OR:$<CONFIG:Debug>,$<CONFIG:Release>>:SENTWIN_DEVELOPMENT_SHADER_DIR="${SHADER_BINARY_DIR}">
        $<$<OR:$<CONFIG:Debug>,$<CONFIG:Release>>:SENTWIN_DEVELOPMENT_EDITOR_EXECUTABLE="$<TARGET_FILE:SenTwinEditor>">
        SENTWIN_DEVELOPMENT_BUILD_TYPE="$<CONFIG>"
)

set_property(TARGET SenTwinHub
    PROPERTY VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
set_property(TARGET SenTwinHub PROPERTY WIN32_EXECUTABLE TRUE)

# Compile each public header as the first include, without a PCH or unity build.
# This opt-in compile-only check does not link the editor or create a test exe.
add_library(SenTwinEditorHeaderChecks OBJECT EXCLUDE_FROM_ALL
    tests/editor/EditorLayerHeaderCheck.cpp
    tests/editor/ImGuiLayerHeaderCheck.cpp
    tests/editor/CameraComponentDrawerHeaderCheck.cpp
    tests/editor/DirectionalLightComponentDrawerHeaderCheck.cpp
    tests/editor/LocalLightHeaderCheck.cpp
    tests/editor/InspectorPropertyEditCoordinatorHeaderCheck.cpp
    tests/editor/TransformComponentDrawerHeaderCheck.cpp
    tests/editor/InspectorResourceHeaderCheck.cpp
    tests/editor/ModelComponentDrawerHeaderCheck.cpp
    tests/editor/ColliderComponentDrawerHeaderCheck.cpp
    tests/editor/UIComponentDrawersHeaderCheck.cpp
    tests/editor/ScriptComponentDrawerHeaderCheck.cpp
    tests/editor/AssetInspectorPanelHeaderCheck.cpp
    tests/editor/InspectorIntegrationHeaderCheck.cpp
    tests/editor/InspectorObjectControllerHeaderCheck.cpp
    tests/editor/BehaviorComponentDrawerHeaderCheck.cpp
    tests/editor/InspectorPrefabSectionHeaderCheck.cpp
    tests/editor/RigidbodyComponentDrawerHeaderCheck.cpp
    tests/editor/MeshRendererComponentDrawerHeaderCheck.cpp
    tests/editor/InspectorEditControllerHeaderCheck.cpp)
set_target_properties(SenTwinEditorHeaderChecks PROPERTIES
    UNITY_BUILD OFF DISABLE_PRECOMPILE_HEADERS ON)
target_include_directories(SenTwinEditorHeaderChecks PRIVATE src ${STB_INCLUDE_DIR})
target_link_libraries(SenTwinEditorHeaderChecks PRIVATE
    Vulkan::Vulkan glfw glm::glm spdlog::spdlog imgui::imgui
    imguizmo::imguizmo nlohmann_json::nlohmann_json)

target_link_libraries(SenTwinEditor
    PRIVATE
        SenTwinCoordinateQueries
        SenTwinRuntimeHostServices
        SenTwinTextEditing
        SenTwinDotNetHost
        SenTwinPhysics
        Vulkan::Vulkan
        glfw
        glm::glm
        spdlog::spdlog
        imgui::imgui
        imguizmo::imguizmo
        nlohmann_json::nlohmann_json
        SenTwinAssimpImporter
        Threads::Threads
)
if(WIN32)
    target_link_libraries(SenTwinEditor PRIVATE comdlg32 shell32 bcrypt)
endif()

# The development Editor loads SenTwin.ScriptHost directly from the managed build
# output. Keep the native executable and managed ABI in one build transaction so
# an incremental native rebuild cannot start against a stale ScriptHost DLL.
add_dependencies(SenTwinEditor CompileShaders SenTwinManaged)

target_compile_definitions(SenTwinEditor
    PRIVATE
        $<$<CONFIG:Debug>:SENTWIN_DEVELOPMENT_ROOT="${CMAKE_SOURCE_DIR}">
        $<$<CONFIG:Debug>:SENTWIN_DEVELOPMENT_SHADER_DIR="${SHADER_BINARY_DIR}">
        $<$<CONFIG:Debug>:SENTWIN_DEVELOPMENT_DOTNET_ROOT="${SENTWIN_DEVELOPMENT_DOTNET_ROOT}">
        $<$<CONFIG:Debug>:SENTWIN_DEVELOPMENT_MANAGED_ASSEMBLIES_DIR="${CMAKE_SOURCE_DIR}/managed/SenTwin.ScriptHost/bin/$<CONFIG>/net10.0">
        $<$<CONFIG:Debug>:SENTWIN_DEVELOPMENT_SCRIPT_COMPILER="${CMAKE_SOURCE_DIR}/tools/SenTwin.ScriptCompiler/bin/$<CONFIG>/net10.0/SenTwin.ScriptCompiler${SENTWIN_SCRIPT_COMPILER_SUFFIX}">
        $<$<CONFIG:Debug>:SENTWIN_DEVELOPMENT_PROJECT_FALLBACK=1>
)

# Hub exposes the loose Release executable as a development candidate too.
# Keep these paths local to the entry point: changing startup paths must not
# invalidate every Editor translation unit. Installed resources take precedence.
set_property(SOURCE src/main.cpp APPEND PROPERTY COMPILE_DEFINITIONS
    $<$<CONFIG:Release>:SENTWIN_DEVELOPMENT_ROOT="${CMAKE_SOURCE_DIR}">
    $<$<CONFIG:Release>:SENTWIN_DEVELOPMENT_SHADER_DIR="${SHADER_BINARY_DIR}">
    $<$<CONFIG:Release>:SENTWIN_DEVELOPMENT_DOTNET_ROOT="${SENTWIN_DEVELOPMENT_DOTNET_ROOT}">
    $<$<CONFIG:Release>:SENTWIN_DEVELOPMENT_MANAGED_ASSEMBLIES_DIR="${CMAKE_SOURCE_DIR}/managed/SenTwin.ScriptHost/bin/$<CONFIG>/net10.0">
    $<$<CONFIG:Release>:SENTWIN_DEVELOPMENT_SCRIPT_COMPILER="${CMAKE_SOURCE_DIR}/tools/SenTwin.ScriptCompiler/bin/$<CONFIG>/net10.0/SenTwin.ScriptCompiler${SENTWIN_SCRIPT_COMPILER_SUFFIX}">
)

set_property(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    PROPERTY VS_STARTUP_PROJECT SenTwinEditor)
set_property(TARGET SenTwinEditor
    PROPERTY VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
if(WIN32)
    add_custom_command(TARGET SenTwinEditor POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${SENTWIN_DOTNET_HOST_NATIVE_DIR}/${SENTWIN_NETHOST_RUNTIME_FILENAME}"
            "$<TARGET_FILE_DIR:SenTwinEditor>"
        COMMENT "Deploying nethost next to SenTwinEditor"
        VERBATIM)
endif()

# Portable Windows distribution. The installed editor resolves all writable
# and read-only runtime paths relative to SenTwinEditor.exe.
if(MSVC)
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION "Hub")
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_COMPONENT Hub)
    include(InstallRequiredSystemLibraries)
    install(FILES ${CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS}
        DESTINATION "Editors/${PROJECT_VERSION}"
        COMPONENT Editor)
endif()

install(CODE [[
    if(POLICY CMP0207)
        cmake_policy(SET CMP0207 NEW)
    endif()
]])

if(WIN32)
    set(SENTWIN_PACKAGE_PLATFORM "windows")
    if(SENTWIN_DOTNET_HOST_RID STREQUAL "win-arm64")
        set(SENTWIN_PACKAGE_ARCHITECTURE "arm64")
    elseif(SENTWIN_DOTNET_HOST_RID STREQUAL "win-x86")
        set(SENTWIN_PACKAGE_ARCHITECTURE "x86")
    else()
        set(SENTWIN_PACKAGE_ARCHITECTURE "x64")
    endif()
    set(SENTWIN_DOTNET_EXECUTABLE_FILENAME "dotnet.exe")
    set(SENTWIN_CORECLR_FILENAME "coreclr.dll")
    set(SENTWIN_HOSTPOLICY_FILENAME "hostpolicy.dll")
    install(FILES
        "${SENTWIN_DOTNET_HOST_NATIVE_DIR}/${SENTWIN_NETHOST_RUNTIME_FILENAME}"
        DESTINATION "Editors/${PROJECT_VERSION}"
        COMPONENT Editor)
    # VS creates a second startup item for executables with target install
    # destinations in the CMake File API. Stage these two through the component
    # installer so their build-tree executables are the available startup targets.
    function(sentwin_install_windows_executable target component destination)
        string(CONFIGURE [[
            file(INSTALL DESTINATION "${CMAKE_INSTALL_PREFIX}/@destination@"
                TYPE EXECUTABLE FILES "$<TARGET_FILE:@target@>")
            file(GET_RUNTIME_DEPENDENCIES
                EXECUTABLES "$<TARGET_FILE:@target@>"
                RESOLVED_DEPENDENCIES_VAR _sentwin_runtime_dependencies
                PRE_EXCLUDE_REGEXES "api-ms-.*" "ext-ms-.*"
                POST_EXCLUDE_REGEXES ".*[\\/]system32[\\/].*")
            foreach(_sentwin_dependency IN LISTS _sentwin_runtime_dependencies)
                file(INSTALL DESTINATION "${CMAKE_INSTALL_PREFIX}/@destination@"
                    TYPE SHARED_LIBRARY FILES "${_sentwin_dependency}" FOLLOW_SYMLINK_CHAIN)
            endforeach()
        ]] install_code @ONLY)
        install(CODE "${install_code}" COMPONENT "${component}")
    endfunction()

    sentwin_install_windows_executable(SenTwinHub Hub Hub)
    sentwin_install_windows_executable(SenTwinEditor Editor "Editors/${PROJECT_VERSION}")
    # The Editor carries only a clean Player runtime template. Project Scenes,
    # ScriptAssemblies and Artifacts are added later by PlayerBuildService.
    set(_sentwin_player_template "Editors/${PROJECT_VERSION}/Player")
    install(TARGETS SenTwinPlayer RUNTIME DESTINATION "${_sentwin_player_template}" COMPONENT Editor)
    install(FILES
        "$<TARGET_FILE:glfw>" "$<TARGET_FILE:spdlog::spdlog>" "$<TARGET_FILE:fmt::fmt>"
        "${SENTWIN_PLAYER_VULKAN_LOADER}"
        "${SENTWIN_DOTNET_HOST_NATIVE_DIR}/${SENTWIN_NETHOST_RUNTIME_FILENAME}"
        DESTINATION "${_sentwin_player_template}" COMPONENT Editor)
    foreach(_player_shader IN ITEMS
            mesh.vert.spv mesh_skin.vert.spv mesh.frag.spv mesh_point_shadow.frag.spv procedural_sky.vert.spv procedural_sky.frag.spv
            grid.vert.spv grid.frag.spv runtime_ui_rect.vert.spv runtime_ui_rect.frag.spv
            runtime_ui_world.vert.spv
            runtime_ui_text.vert.spv runtime_ui_text.frag.spv
            runtime_ui_texture.vert.spv runtime_ui_texture.frag.spv
            shadow_depth.vert.spv spot_shadow_depth.vert.spv spot_shadow_depth.frag.spv hiz_build.comp.spv occlusion_cull.comp.spv
            selection_mask.vert.spv selection_mask.frag.spv selection_outline.frag.spv
            player_present.vert.spv player_present.frag.spv view_display.frag.spv)
        install(FILES "${SHADER_BINARY_DIR}/${_player_shader}"
            DESTINATION "${_sentwin_player_template}/Data/Shaders" COMPONENT Editor)
    endforeach()
    install(FILES "${CMAKE_SOURCE_DIR}/assets/editor/fonts/Inter-Regular.otf"
        "${CMAKE_SOURCE_DIR}/assets/hub/fonts/SourceHanSansSC-Medium.otf"
        DESTINATION "${_sentwin_player_template}/Data/Fonts" COMPONENT Editor)
    install(FILES "${CMAKE_SOURCE_DIR}/assets/editor/fonts/Inter-OFL.txt"
        "${CMAKE_SOURCE_DIR}/assets/hub/fonts/SourceHanSans-OFL.txt"
        DESTINATION "${_sentwin_player_template}/Data/Licenses" COMPONENT Editor)
    install(FILES "${SENTWIN_DEVELOPMENT_DOTNET_ROOT}/LICENSE.txt"
        DESTINATION "${_sentwin_player_template}/Data/Licenses"
        RENAME "dotnet-LICENSE.txt" COMPONENT Editor)
    install(FILES "${SENTWIN_DEVELOPMENT_DOTNET_ROOT}/ThirdPartyNotices.txt"
        DESTINATION "${_sentwin_player_template}/Data/Licenses"
        RENAME "dotnet-ThirdPartyNotices.txt" COMPONENT Editor)
    foreach(_player_license IN ITEMS glfw3 spdlog fmt vulkan-loader)
        set(_license_file "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/${_player_license}/copyright")
        install(FILES "${_license_file}"
            DESTINATION "${_sentwin_player_template}/Data/Licenses"
            RENAME "${_player_license}.txt" COMPONENT Editor)
    endforeach()
    install(FILES "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/joltphysics/copyright"
        DESTINATION "${_sentwin_player_template}/Data/Licenses"
        RENAME "Jolt-MIT.txt" COMPONENT Editor)
    install(FILES "${sentwin_utf8proc_SOURCE_DIR}/LICENSE.md"
        DESTINATION "${_sentwin_player_template}/Data/Licenses"
        RENAME "utf8proc-LICENSE.md" COMPONENT Editor)
else()
    if(APPLE)
        set(SENTWIN_PACKAGE_PLATFORM "macos")
    else()
        set(SENTWIN_PACKAGE_PLATFORM "linux")
    endif()
    if(SENTWIN_DOTNET_HOST_RID MATCHES "arm64$")
        set(SENTWIN_PACKAGE_ARCHITECTURE "arm64")
    else()
        set(SENTWIN_PACKAGE_ARCHITECTURE "x64")
    endif()
    set(SENTWIN_DOTNET_EXECUTABLE_FILENAME "dotnet")
    set(SENTWIN_CORECLR_FILENAME "libcoreclr.so")
    set(SENTWIN_HOSTPOLICY_FILENAME "libhostpolicy.so")
    install(TARGETS SenTwinHub RUNTIME DESTINATION Hub COMPONENT Hub)
    install(TARGETS SenTwinEditor
        RUNTIME DESTINATION "Editors/${PROJECT_VERSION}"
        COMPONENT Editor)
endif()

# The Editor component owns its private CoreCLR and managed toolchain. The Hub
# component deliberately has no install rule for Runtime, Managed, or scripts.
install(FILES
    "${SENTWIN_DEVELOPMENT_DOTNET_ROOT}/${SENTWIN_DOTNET_EXECUTABLE_FILENAME}"
    DESTINATION "Editors/${PROJECT_VERSION}/Runtime/dotnet"
    PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE
    COMPONENT Editor)
install(DIRECTORY "${SENTWIN_DOTNET_HOSTFXR_SOURCE_DIR}/"
    DESTINATION "Editors/${PROJECT_VERSION}/Runtime/dotnet/host/fxr/${SENTWIN_DOTNET_RUNTIME_VERSION}"
    USE_SOURCE_PERMISSIONS
    COMPONENT Editor)
install(DIRECTORY "${SENTWIN_DOTNET_RUNTIME_SOURCE_DIR}/"
    DESTINATION "Editors/${PROJECT_VERSION}/Runtime/dotnet/shared/Microsoft.NETCore.App/${SENTWIN_DOTNET_RUNTIME_VERSION}"
    USE_SOURCE_PERMISSIONS
    COMPONENT Editor)
install(FILES
    "${SENTWIN_DEVELOPMENT_DOTNET_ROOT}/LICENSE.txt"
    DESTINATION "Editors/${PROJECT_VERSION}/Licenses/Managed"
    RENAME "dotnet-LICENSE.txt"
    COMPONENT Editor)
install(FILES
    "${SENTWIN_DEVELOPMENT_DOTNET_ROOT}/ThirdPartyNotices.txt"
    DESTINATION "Editors/${PROJECT_VERSION}/Licenses/Managed"
    RENAME "dotnet-ThirdPartyNotices.txt"
    COMPONENT Editor)
install(FILES "${sentwin_utf8proc_SOURCE_DIR}/LICENSE.md"
    DESTINATION "Editors/${PROJECT_VERSION}/Licenses"
    RENAME "utf8proc-LICENSE.md" COMPONENT Editor)
add_custom_command(TARGET SenTwinEditor POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:SenTwinEditor>/Licenses"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${sentwin_utf8proc_SOURCE_DIR}/LICENSE.md"
        "$<TARGET_FILE_DIR:SenTwinEditor>/Licenses/utf8proc-LICENSE.md")
set(SENTWIN_JOLT_LICENSE
    "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/joltphysics/copyright")
if(NOT EXISTS "${SENTWIN_JOLT_LICENSE}")
    message(FATAL_ERROR "Jolt Physics license notice is missing: ${SENTWIN_JOLT_LICENSE}")
endif()
install(FILES "${SENTWIN_JOLT_LICENSE}"
    DESTINATION "Editors/${PROJECT_VERSION}/Licenses/Physics"
    RENAME "Jolt-MIT.txt"
    COMPONENT Editor)
install(DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/managed-package/$<CONFIG>/Managed/"
    DESTINATION "Editors/${PROJECT_VERSION}/Managed"
    COMPONENT Editor)
install(DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/managed-package/$<CONFIG>/Tools/SenTwin.ScriptCompiler/"
    DESTINATION "Editors/${PROJECT_VERSION}/Tools/SenTwin.ScriptCompiler"
    USE_SOURCE_PERMISSIONS
    COMPONENT Editor)
install(DIRECTORY "${SHADER_BINARY_DIR}/"
    DESTINATION "Editors/${PROJECT_VERSION}/shaders"
    COMPONENT Editor
    FILES_MATCHING PATTERN "*.spv"
)
install(DIRECTORY "${CMAKE_SOURCE_DIR}/assets/editor/"
    DESTINATION "Editors/${PROJECT_VERSION}/assets/editor"
    COMPONENT Editor
)
# Fail configuration rather than distribute the existing Inter fonts without notice.
if(NOT EXISTS "${CMAKE_SOURCE_DIR}/assets/editor/fonts/Inter-OFL.txt")
    message(FATAL_ERROR "Editor Inter font license notice is missing")
endif()
install(DIRECTORY "${CMAKE_SOURCE_DIR}/Templates/"
    DESTINATION "Editors/${PROJECT_VERSION}/Templates"
    COMPONENT Editor
)
execute_process(
    COMMAND git rev-parse --short=12 HEAD
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    OUTPUT_VARIABLE SENTWIN_BUILD_COMMIT
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET)
if(NOT SENTWIN_BUILD_COMMIT)
    set(SENTWIN_BUILD_COMMIT "unknown")
endif()
configure_file(
    "${CMAKE_SOURCE_DIR}/cmake/EditorManifest.json.in"
    "${CMAKE_CURRENT_BINARY_DIR}/EditorManifest.generated.json"
    @ONLY)
file(GENERATE
    OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/EditorManifest.json"
    INPUT "${CMAKE_CURRENT_BINARY_DIR}/EditorManifest.generated.json")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/.sentwin-editor-complete"
    "SenTwinEditor ${PROJECT_VERSION} installation complete\n")
configure_file(
    "${CMAKE_SOURCE_DIR}/cmake/ManagedLicenses.json.in"
    "${CMAKE_CURRENT_BINARY_DIR}/ManagedLicenses.json"
    @ONLY)
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/EditorManifest.json"
    "${CMAKE_CURRENT_BINARY_DIR}/.sentwin-editor-complete"
    DESTINATION "Editors/${PROJECT_VERSION}"
    COMPONENT Editor)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/ManagedLicenses.json"
    DESTINATION "Editors/${PROJECT_VERSION}"
    COMPONENT Editor)
install(FILES
    "${CMAKE_SOURCE_DIR}/assets/hub/fonts/SourceHanSansSC-Medium.otf"
    "${CMAKE_SOURCE_DIR}/assets/hub/fonts/SourceHanSansSC-Bold.otf"
    "${CMAKE_SOURCE_DIR}/assets/hub/fonts/SourceHanSans-OFL.txt"
    "${CMAKE_SOURCE_DIR}/assets/hub/fonts/README.md"
    DESTINATION "Hub/Resources/fonts"
    COMPONENT Hub
)
install(DIRECTORY "${CMAKE_SOURCE_DIR}/assets/editor/icons/"
    DESTINATION "Hub/Resources/icons"
    COMPONENT Hub
)
install(FILES "${CMAKE_SOURCE_DIR}/assets/hub/icons/hub-brand.png"
    DESTINATION "Hub/Resources/icons" COMPONENT Hub)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(SENTWIN_PACKAGE_README "README-Linux.txt")
else()
    set(SENTWIN_PACKAGE_README "README-Windows.txt")
endif()
configure_file(
    "${CMAKE_SOURCE_DIR}/packaging/${SENTWIN_PACKAGE_README}"
    "${CMAKE_CURRENT_BINARY_DIR}/${SENTWIN_PACKAGE_README}"
    @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/${SENTWIN_PACKAGE_README}"
    DESTINATION .
    COMPONENT Hub
)

configure_file(
    "${CMAKE_SOURCE_DIR}/cmake/VerifyHubPackage.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/VerifyHubPackage.cmake"
    @ONLY
)
configure_file(
    "${CMAKE_SOURCE_DIR}/cmake/VerifyEditorPackage.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/VerifyEditorPackage.cmake"
    @ONLY
)
if(WIN32)
    install(SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/VerifyHubPackage.cmake"
        COMPONENT Hub)
    install(SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/VerifyEditorPackage.cmake"
        COMPONENT Editor)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    include(cmake/LinuxDistribution.cmake)
endif()

set(CPACK_GENERATOR "ZIP")
set(CPACK_PACKAGE_NAME "SenTwin")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY ON)
set(CPACK_ARCHIVE_COMPONENT_INSTALL ON)
set(CPACK_COMPONENTS_GROUPING IGNORE)
set(CPACK_COMPONENTS_ALL Hub Editor)
set(CPACK_ARCHIVE_HUB_FILE_NAME
    "SenTwinHub-${CPACK_PACKAGE_VERSION}-${SENTWIN_PACKAGE_PLATFORM}-${SENTWIN_PACKAGE_ARCHITECTURE}")
set(CPACK_ARCHIVE_EDITOR_FILE_NAME
    "SenTwinEditor-${CPACK_PACKAGE_VERSION}-${SENTWIN_PACKAGE_PLATFORM}-${SENTWIN_PACKAGE_ARCHITECTURE}")
include(CPack)

configure_file(
    "${CMAKE_SOURCE_DIR}/cmake/BuildEditorDistribution.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/BuildEditorDistribution.cmake"
    @ONLY)
add_custom_target(SenTwinEditorDistributionPackage
    COMMAND "${CMAKE_COMMAND}" -DSENTWIN_CONFIG=$<CONFIG>
        -P "${CMAKE_CURRENT_BINARY_DIR}/BuildEditorDistribution.cmake"
    DEPENDS SenTwinEditor CompileShaders SenTwinManagedDistribution
    COMMENT "Building validated SenTwin Editor distribution ZIP"
    VERBATIM)

# Developer installation is an explicit, dependency-complete operation. Unlike
# INSTALL it does not first build every test executable, and unlike --install
# alone it also prepares the private managed distribution and Player template.
set(_sentwin_editor_install_dependencies SenTwinEditor CompileShaders SenTwinManagedDistribution)
if(TARGET SenTwinPlayer)
    list(APPEND _sentwin_editor_install_dependencies SenTwinPlayer)
endif()
add_custom_target(SenTwinEditorInstall
    # This explicit development invocation allows installed sibling components.
    # Plain --install/CPack keep their strict isolated-package validation.
    COMMAND "${CMAKE_COMMAND}"
        "-DCMAKE_INSTALL_CONFIG_NAME=$<CONFIG>"
        "-DCMAKE_INSTALL_COMPONENT=Editor"
        "-DCMAKE_INSTALL_PREFIX=${CMAKE_INSTALL_PREFIX}"
        -DSENTWIN_DEVELOPMENT_INSTALL=ON
        -P "${CMAKE_CURRENT_BINARY_DIR}/cmake_install.cmake"
    DEPENDS ${_sentwin_editor_install_dependencies}
    COMMENT "Installing complete development Editor without native test builds"
    USES_TERMINAL
    VERBATIM)

# The project-specific Player output is produced by PlayerBuildService. It is
# never synthesized from the Editor installation or the entire project tree.
set(SENTWIN_PLAYER_BUILD_OUTPUT "" CACHE PATH "Validated PlayerBuildService output to package")
set(SENTWIN_PLAYER_ZIP_OUTPUT "" CACHE FILEPATH "New portable Player ZIP path")
add_custom_target(VerifyPlayerPackage
    COMMAND "${CMAKE_COMMAND}" -DPLAYER_PACKAGE_DIR=${SENTWIN_PLAYER_BUILD_OUTPUT}
        -P "${CMAKE_SOURCE_DIR}/cmake/VerifyPlayerPackage.cmake"
    COMMENT "Verifying an explicitly selected Player build output"
    VERBATIM)
add_custom_target(SenTwinPlayerDistributionPackage
    COMMAND "${CMAKE_COMMAND}" -DPLAYER_PACKAGE_DIR=${SENTWIN_PLAYER_BUILD_OUTPUT}
        -DPLAYER_ZIP_OUTPUT=${SENTWIN_PLAYER_ZIP_OUTPUT}
        -P "${CMAKE_SOURCE_DIR}/cmake/BuildPlayerDistribution.cmake"
    COMMENT "Packaging verified PlayerBuildService output as a portable ZIP"
    VERBATIM)

if(BUILD_TESTING)
    add_executable(SenTwinCoordinateQueryTests
        tests/math/CoordinateQueryTests.cpp
        tests/math/GeometryQueryTests.cpp
        tests/math/ScreenMappingTests.cpp)
    target_link_libraries(SenTwinCoordinateQueryTests PRIVATE SenTwinCoordinateQueries)
    add_test(NAME SenTwinCoordinateQueryTests COMMAND SenTwinCoordinateQueryTests)

    # Compatibility against the actual Camera implementations, without linking
    # Scene.cpp, EditorLayer.cpp, ImGui or a Vulkan renderer/window host.
    add_executable(SenTwinCoordinateCameraTests
        tests/math/CoordinateCameraTests.cpp
        src/Camera.cpp src/editor/EditorCamera.cpp
        src/assets/core/AssetBounds.cpp
        src/input/GLFWPlatformInputBackend.cpp src/input/GlfwInputKeyMap.cpp
        src/input/InputDeviceState.cpp src/input/WindowsTextInput.cpp
        src/scene/CameraObject.cpp src/scene/Transform.cpp)
    target_link_libraries(SenTwinCoordinateCameraTests PRIVATE SenTwinCoordinateQueries glfw)
    add_test(NAME SenTwinCoordinateCameraTests COMMAND SenTwinCoordinateCameraTests)
    add_executable(SenTwinViewportCoordinateTests tests/math/ViewportInteractionTests.cpp)
    target_link_libraries(SenTwinViewportCoordinateTests PRIVATE SenTwinCoordinateQueries)
    add_test(NAME SenTwinViewportCoordinateTests COMMAND SenTwinViewportCoordinateTests)

    add_executable(SenTwinRuntimeUIInputFieldTests
        src/runtime/ui/UIWorldPointer.cpp
        src/runtime/ui/UIWorldCanvasGeometry.cpp src/assets/core/AssetBounds.cpp
        tests/runtime/UIWorldInputFieldTests.cpp
        tests/runtime/RuntimeUIInputFieldTests.cpp
        tests/runtime/RuntimeUIInputFieldInteractionTests.cpp
        src/runtime/ui/RuntimeFont.cpp src/runtime/ui/UITextLayout.cpp
        src/runtime/ui/RuntimeUIInputFieldSystem.cpp src/runtime/ui/UIHitTester.cpp
        src/input/InputDeviceState.cpp src/input/InputRouter.cpp src/input/InputActionRuntime.cpp
        src/scene/GameObjectId.cpp)
    target_link_libraries(SenTwinRuntimeUIInputFieldTests PRIVATE SenTwinTextEditing glm::glm nlohmann_json::nlohmann_json)
    target_include_directories(SenTwinRuntimeUIInputFieldTests PRIVATE ${STB_INCLUDE_DIR})
    target_link_libraries(SenTwinRuntimeUIInputFieldTests PRIVATE SenTwinCoordinateQueries)
    target_compile_definitions(SenTwinRuntimeUIInputFieldTests PRIVATE
        SENTWIN_TEST_FONT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/assets/editor/fonts")
    add_test(NAME SenTwinRuntimeUIInputFieldTests COMMAND SenTwinRuntimeUIInputFieldTests)

    add_executable(SenTwinTextEditModelTests tests/runtime/TextEditModelTests.cpp)
    target_link_libraries(SenTwinTextEditModelTests PRIVATE SenTwinTextEditing)
    target_compile_definitions(SenTwinTextEditModelTests PRIVATE
        SENTWIN_GRAPHEME_TEST_DATA="${CMAKE_SOURCE_DIR}/tests/runtime/data/GraphemeBreakTest-17.0.0.txt")
    add_test(NAME SenTwinTextEditModelTests COMMAND SenTwinTextEditModelTests)

    add_executable(SenTwinUITextLayoutTests
        tests/runtime/UITextLayoutTests.cpp
        src/runtime/ui/RuntimeFont.cpp
        src/runtime/ui/UITextLayout.cpp
        src/scene/GameObjectId.cpp)
    target_include_directories(SenTwinUITextLayoutTests PRIVATE src ${STB_INCLUDE_DIR})
    target_compile_definitions(SenTwinUITextLayoutTests PRIVATE
        SENTWIN_TEST_FONT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/assets/editor/fonts")
    add_test(NAME SenTwinUITextLayoutTests COMMAND SenTwinUITextLayoutTests)

    add_executable(SenTwinRuntimeFontTests
        tests/runtime/RuntimeFontTests.cpp
        src/runtime/ui/RuntimeFont.cpp)
    target_include_directories(SenTwinRuntimeFontTests PRIVATE src ${STB_INCLUDE_DIR})
    target_compile_definitions(SenTwinRuntimeFontTests PRIVATE
        SENTWIN_TEST_FONT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/assets/editor/fonts")
    add_test(NAME SenTwinRuntimeFontTests COMMAND SenTwinRuntimeFontTests)

    add_executable(SenTwinRuntimeUIDrawCommandTests
        tests/runtime/RuntimeUIDrawCommandTests.cpp
        src/scene/GameObjectId.cpp
        src/runtime/ui/UIDrawCommand.cpp
        src/runtime/ui/RuntimeFont.cpp
        src/runtime/ui/UITextLayout.cpp
        src/rhi/vulkan/ui/RuntimeUIRenderPass.cpp
        src/VulkanBufferUtils.cpp)
    target_include_directories(SenTwinRuntimeUIDrawCommandTests PRIVATE src ${STB_INCLUDE_DIR})
    target_link_libraries(SenTwinRuntimeUIDrawCommandTests PRIVATE Vulkan::Vulkan)
    add_test(NAME SenTwinRuntimeUIDrawCommandTests
        COMMAND SenTwinRuntimeUIDrawCommandTests)

    add_executable(SenTwinUIHitTesterTests
        tests/runtime/UIHitTesterTests.cpp
        src/scene/GameObjectId.cpp
        src/runtime/ui/UIHitTester.cpp
        src/runtime/ui/UIDrawCommand.cpp
        src/runtime/ui/UIRuntimeLayoutSystem.cpp
        src/input/InputRouter.cpp
        src/input/InputDeviceState.cpp)
    target_include_directories(SenTwinUIHitTesterTests PRIVATE src)
    add_test(NAME SenTwinUIHitTesterTests COMMAND SenTwinUIHitTesterTests)

    add_executable(SenTwinRuntimeUIPointerEventTests
        tests/runtime/RuntimeUIPointerEventTests.cpp
        src/scene/GameObjectId.cpp
        src/runtime/ui/RuntimeUIPointerEventSystem.cpp
        src/runtime/ui/UIHitTester.cpp
        src/input/InputRouter.cpp
        src/input/InputDeviceState.cpp)
    target_include_directories(SenTwinRuntimeUIPointerEventTests PRIVATE src)
    add_test(NAME SenTwinRuntimeUIPointerEventTests
        COMMAND SenTwinRuntimeUIPointerEventTests)

    add_executable(SenTwinRuntimeUIKeyboardEventTests
        tests/runtime/RuntimeUIKeyboardEventTests.cpp
        src/scene/GameObjectId.cpp
        src/runtime/ui/RuntimeUIKeyboardEventSystem.cpp
        src/input/InputActionRuntime.cpp
        src/input/InputActionSnapshot.cpp
        src/input/InputRouter.cpp
        src/input/InputDeviceState.cpp)
    target_include_directories(SenTwinRuntimeUIKeyboardEventTests PRIVATE src)
    add_test(NAME SenTwinRuntimeUIKeyboardEventTests
        COMMAND SenTwinRuntimeUIKeyboardEventTests)

    add_executable(SenTwinUIRuntimeLayoutSystemTests
        tests/runtime/UIRuntimeLayoutSystemTests.cpp
        src/scene/GameObjectId.cpp
        src/runtime/ui/UIRuntimeLayoutSystem.cpp
        src/runtime/ui/UIDrawCommand.cpp)
    target_include_directories(SenTwinUIRuntimeLayoutSystemTests PRIVATE src)
    add_test(NAME SenTwinUIRuntimeLayoutSystemTests
        COMMAND SenTwinUIRuntimeLayoutSystemTests)
    add_executable(SenTwinUIWorldCanvasGeometryTests
        tests/runtime/UIWorldCanvasGeometryTests.cpp
        src/runtime/ui/UIWorldCanvasGeometry.cpp src/runtime/ui/UIRuntimeLayoutSystem.cpp
        src/scene/GameObjectId.cpp src/assets/core/AssetBounds.cpp)
    target_include_directories(SenTwinUIWorldCanvasGeometryTests PRIVATE src)
    target_link_libraries(SenTwinUIWorldCanvasGeometryTests PRIVATE glm::glm nlohmann_json::nlohmann_json)
    add_test(NAME SenTwinUIWorldCanvasGeometryTests COMMAND SenTwinUIWorldCanvasGeometryTests)
    add_executable(SenTwinUIWorldPointerTests tests/runtime/UIWorldPointerTests.cpp
        src/runtime/ui/UIWorldPointer.cpp src/runtime/ui/UIWorldCanvasGeometry.cpp
        src/runtime/ui/RuntimeUIPointerEventSystem.cpp src/runtime/ui/UIHitTester.cpp
        src/input/InputDeviceState.cpp src/scene/GameObjectId.cpp src/assets/core/AssetBounds.cpp)
    target_include_directories(SenTwinUIWorldPointerTests PRIVATE src)
    target_link_libraries(SenTwinUIWorldPointerTests PRIVATE SenTwinCoordinateQueries)
    add_test(NAME SenTwinUIWorldPointerTests COMMAND SenTwinUIWorldPointerTests)
    add_executable(SenTwinUIWorldCanvasCacheTests tests/runtime/UIWorldCanvasCacheTests.cpp
        src/runtime/ui/UIRuntimeLayoutSystem.cpp src/runtime/ui/UITextLayout.cpp
        src/runtime/ui/RuntimeFont.cpp src/scene/GameObjectId.cpp)
    target_include_directories(SenTwinUIWorldCanvasCacheTests PRIVATE src ${STB_INCLUDE_DIR})
    target_link_libraries(SenTwinUIWorldCanvasCacheTests PRIVATE SenTwinCoordinateQueries)
    target_compile_definitions(SenTwinUIWorldCanvasCacheTests PRIVATE
        SENTWIN_TEST_FONT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/assets/editor/fonts")
    add_test(NAME SenTwinUIWorldCanvasCacheTests COMMAND SenTwinUIWorldCanvasCacheTests)

    add_executable(SenTwinRuntimeUiFoundationTests
        tests/runtime/RuntimeUiFoundationTests.cpp
        src/scene/GameObjectId.cpp
        src/runtime/ui/RuntimeUiTypes.cpp
        src/runtime/ui/RuntimeUiSession.cpp)
    target_include_directories(SenTwinRuntimeUiFoundationTests PRIVATE src)
    add_test(NAME SenTwinRuntimeUiFoundationTests
        COMMAND SenTwinRuntimeUiFoundationTests)

    add_executable(SenTwinInputFoundationTests
        tests/input/InputFoundationTests.cpp
        ${SENTWIN_INPUT_SOURCES})
    target_include_directories(SenTwinInputFoundationTests PRIVATE src)
    target_link_libraries(SenTwinInputFoundationTests PRIVATE glfw)
    add_test(NAME SenTwinInputFoundationTests COMMAND SenTwinInputFoundationTests)
    set_tests_properties(SenTwinInputFoundationTests PROPERTIES SKIP_RETURN_CODE 77)

    add_executable(SenTwinInputActionTests
        tests/input/InputActionTests.cpp
        ${SENTWIN_INPUT_SOURCES})
    target_include_directories(SenTwinInputActionTests PRIVATE src)
    target_link_libraries(SenTwinInputActionTests PRIVATE glfw)
    add_test(NAME SenTwinInputActionTests COMMAND SenTwinInputActionTests)

    add_executable(SenTwinInputActionAssetTests
        tests/input/InputActionAssetTests.cpp
        src/core/ProjectContext.cpp
        src/assets/AssetUuid.cpp
        src/assets/registry/AssetRegistryEntry.cpp
        src/assets/registry/AssetRegistry.cpp
        src/assets/registry/AssetRegistryScanner.cpp
        src/assets/prefab/PrefabAssetIdentity.cpp
        src/assets/input/InputActionAssetIdentity.cpp
        src/assets/MaterialAssetSerializer.cpp
        src/assets/input/InputActionAssetSerializer.cpp
        src/assets/input/InputActionAssetLoadService.cpp
        src/input/InputDeviceState.cpp
        src/input/InputActionRuntime.cpp
        src/editor/ProjectAssetEventQueue.cpp
        src/editor/InputActionAssetCreationService.cpp)
    target_include_directories(SenTwinInputActionAssetTests PRIVATE src)
    target_link_libraries(SenTwinInputActionAssetTests PRIVATE
        nlohmann_json::nlohmann_json glm::glm)
    add_test(NAME SenTwinInputActionAssetTests COMMAND SenTwinInputActionAssetTests)

    add_executable(SenTwinInputActionsEditorModelTests
        tests/editor/InputActionsEditorModelTests.cpp
        src/core/ProjectContext.cpp
        src/assets/AssetUuid.cpp
        src/assets/input/InputActionAssetSerializer.cpp
        src/input/InputDeviceState.cpp
        src/input/InputActionRuntime.cpp
        src/editor/InputActionsEditorModel.cpp)
    target_include_directories(SenTwinInputActionsEditorModelTests PRIVATE src)
    target_link_libraries(SenTwinInputActionsEditorModelTests PRIVATE
        nlohmann_json::nlohmann_json glm::glm)
    add_test(NAME SenTwinInputActionsEditorModelTests
        COMMAND SenTwinInputActionsEditorModelTests)

    add_test(NAME SenTwinEditorStartupBindingOrderTests
        COMMAND ${CMAKE_COMMAND} -DSOURCE_ROOT=${CMAKE_SOURCE_DIR}
            -P ${CMAKE_SOURCE_DIR}/tests/editor/VerifyEditorStartupBindingOrder.cmake)
    add_executable(SenTwinEditorStartupValidatorTests
        tests/core/EditorStartupValidatorTests.cpp
        src/core/EditorStartupValidator.cpp
        src/core/EditorRuntimeContext.cpp
        src/hub/EditorManifest.cpp
        src/hub/EditorInstallation.cpp)
    target_link_libraries(SenTwinEditorStartupValidatorTests PRIVATE
        nlohmann_json::nlohmann_json)
    add_test(NAME SenTwinEditorStartupValidatorTests
        COMMAND SenTwinEditorStartupValidatorTests)

    add_executable(SenTwinBuildVersionTests tests/core/BuildVersionTests.cpp)
    add_test(NAME SenTwinBuildVersionTests COMMAND SenTwinBuildVersionTests)

    add_executable(SenTwinEditorInstallationTests
        tests/hub/EditorInstallationTests.cpp
        src/hub/EditorInstallation.cpp)
    add_test(NAME SenTwinEditorInstallationTests
        COMMAND SenTwinEditorInstallationTests)

    add_executable(SenTwinEditorInstallationRegistryTests
        tests/hub/EditorInstallationRegistryTests.cpp
        src/hub/EditorInstallation.cpp
        src/hub/EditorInstallationRegistry.cpp
        src/core/EditorUserDataContext.cpp
        src/core/HubUserDataContext.cpp
        src/core/EditorRuntimeContext.cpp
        src/core/ProjectContext.cpp)
    target_link_libraries(SenTwinEditorInstallationRegistryTests PRIVATE
        nlohmann_json::nlohmann_json)
    add_test(NAME SenTwinEditorInstallationRegistryTests
        COMMAND SenTwinEditorInstallationRegistryTests)

    add_executable(SenTwinEditorInstallationScannerTests
        tests/hub/EditorInstallationScannerTests.cpp
        src/hub/EditorInstallation.cpp
        src/hub/EditorInstallationScanner.cpp
        src/hub/EditorManifest.cpp
        src/hub/EditorVersionResolver.cpp
        src/hub/EditorUninstallService.cpp
        src/hub/EditorInstallationRegistry.cpp
        src/core/EditorUserDataContext.cpp
        src/core/HubUserDataContext.cpp
        src/core/EditorRuntimeContext.cpp
        src/core/ProjectContext.cpp)
    target_link_libraries(SenTwinEditorInstallationScannerTests PRIVATE
        nlohmann_json::nlohmann_json)
    add_test(NAME SenTwinEditorInstallationScannerTests
        COMMAND SenTwinEditorInstallationScannerTests)

    add_executable(SenTwinEditorManifestTests
        tests/hub/EditorManifestTests.cpp
        src/hub/EditorManifest.cpp
        src/hub/EditorInstallation.cpp)
    target_link_libraries(SenTwinEditorManifestTests PRIVATE
        nlohmann_json::nlohmann_json)
    add_test(NAME SenTwinEditorManifestTests COMMAND SenTwinEditorManifestTests)

    add_executable(SenTwinEditorVersionResolverTests
        tests/hub/EditorVersionResolverTests.cpp
        src/hub/EditorVersionResolver.cpp
        src/hub/EditorInstallation.cpp
        src/hub/EditorInstallationRegistry.cpp
        src/core/HubUserDataContext.cpp
        src/core/EditorRuntimeContext.cpp
        src/core/ProjectContext.cpp)
    target_link_libraries(SenTwinEditorVersionResolverTests PRIVATE
        nlohmann_json::nlohmann_json)
    add_test(NAME SenTwinEditorVersionResolverTests
        COMMAND SenTwinEditorVersionResolverTests)

    add_executable(SenTwinEditorUninstallServiceTests
        tests/hub/EditorUninstallServiceTests.cpp
        src/hub/EditorUninstallService.cpp)
    add_test(NAME SenTwinEditorUninstallServiceTests
        COMMAND SenTwinEditorUninstallServiceTests)

    add_executable(SenTwinEditorDistributionPackageTests
        tests/hub/EditorDistributionPackageTests.cpp
        src/hub/EditorDistributionPackage.cpp
        src/hub/EditorInstallationService.cpp
        src/hub/EditorInstallationRegistry.cpp
        src/hub/EditorManifest.cpp
        src/hub/EditorInstallation.cpp
        src/core/HubUserDataContext.cpp
        src/core/EditorUserDataContext.cpp
        src/core/EditorRuntimeContext.cpp
        src/core/ProjectContext.cpp)
    target_link_libraries(SenTwinEditorDistributionPackageTests PRIVATE
        nlohmann_json::nlohmann_json
        $<IF:$<TARGET_EXISTS:MINIZIP::minizip>,MINIZIP::minizip,MINIZIP::minizipstatic>
        bcrypt)
    add_test(NAME SenTwinEditorDistributionPackageTests
        COMMAND SenTwinEditorDistributionPackageTests)

    add_executable(SenTwinHubThemeTests
        tests/hub/HubThemeTests.cpp
        src/hub/HubTheme.cpp)
    target_link_libraries(SenTwinHubThemeTests PRIVATE imgui::imgui)
    add_test(NAME SenTwinHubThemeTests COMMAND SenTwinHubThemeTests)

    if(WIN32)
        add_executable(SenTwinHubWindowChromeTests tests/hub/HubWindowChromeTests.cpp
            src/hub/HubWindowChrome.cpp src/hub/HubTheme.cpp)
        target_include_directories(SenTwinHubWindowChromeTests PRIVATE src)
        target_link_libraries(SenTwinHubWindowChromeTests PRIVATE imgui::imgui dwmapi)
        add_test(NAME SenTwinHubWindowChromeTests COMMAND SenTwinHubWindowChromeTests)
        set_tests_properties(SenTwinHubWindowChromeTests PROPERTIES SKIP_RETURN_CODE 77)
    endif()

    add_executable(SenTwinHubWidgetTests
        tests/hub/HubWidgetTests.cpp
        src/hub/HubTheme.cpp
        src/hub/HubWidgets.cpp
        src/hub/HubProjectCard.cpp
        src/hub/HubCreateProjectForm.cpp
        src/hub/HubInstallsPage.cpp
        src/hub/HubSettingsPage.cpp
        src/hub/HubLocalization.cpp)
    target_link_libraries(SenTwinHubWidgetTests PRIVATE imgui::imgui)
    target_compile_definitions(SenTwinHubWidgetTests PRIVATE SENTWIN_TEST_SOURCE_ROOT="${CMAKE_SOURCE_DIR}")
    add_test(NAME SenTwinHubWidgetTests COMMAND SenTwinHubWidgetTests)

    add_executable(SenTwinHubNavigationTests
        tests/hub/HubNavigationTests.cpp
        src/hub/HubTheme.cpp
        src/hub/HubLocalization.cpp)
    target_link_libraries(SenTwinHubNavigationTests PRIVATE imgui::imgui)
    add_test(NAME SenTwinHubNavigationTests COMMAND SenTwinHubNavigationTests)

    add_executable(SenTwinHubLocalizationTests
        tests/hub/HubLocalizationTests.cpp
        src/hub/HubLocalization.cpp)
    add_test(NAME SenTwinHubLocalizationTests COMMAND SenTwinHubLocalizationTests)

    add_executable(SenTwinHubRuntimeContextTests
        tests/hub/HubRuntimeContextTests.cpp
        src/hub/HubRuntimeContext.cpp
        src/hub/EditorInstallation.cpp
        src/hub/ProjectTemplateCatalog.cpp
        src/core/EditorRuntimeContext.cpp
        src/core/EditorUserDataContext.cpp
        src/core/HubUserDataContext.cpp)
    target_link_libraries(SenTwinHubRuntimeContextTests PRIVATE
        nlohmann_json::nlohmann_json)
    add_test(NAME SenTwinHubRuntimeContextTests
        COMMAND SenTwinHubRuntimeContextTests)

    add_executable(SenTwinHubApplicationTests
        tests/hub/HubApplicationTests.cpp
        src/hub/HubApplication.cpp
        src/core/EditorStartupProgress.cpp
        src/hub/HubProjectViewModel.cpp
        src/hub/HubProjectController.cpp
        src/hub/ProjectValidationJob.cpp
        src/hub/ProjectCreationJob.cpp
        src/hub/OpenExistingProjectJob.cpp
        src/hub/EditorLaunchService.cpp
        src/hub/HubTaskQueue.cpp
        src/hub/HubErrorPresenter.cpp
        src/hub/HubRuntimeContext.cpp
        src/hub/EditorInstallation.cpp
        src/hub/EditorInstallationRegistry.cpp
        src/hub/EditorInstallationScanner.cpp
        src/hub/EditorManifest.cpp
        src/hub/EditorDistributionPackage.cpp
        src/hub/EditorInstallationService.cpp
        src/hub/EditorVersionResolver.cpp
        src/hub/EditorUninstallService.cpp
        src/hub/ProjectTemplateCatalog.cpp
        src/hub/HubPlatformShell.cpp
        src/core/Log.cpp
        src/core/EditorRuntimeContext.cpp
        src/core/EditorUserDataContext.cpp
        src/core/HubUserDataContext.cpp
        src/core/ProjectContext.cpp
        src/core/ProjectDescriptor.cpp
        src/core/ProjectLoader.cpp
        src/core/ProjectCreationService.cpp
        src/core/RecentProjectsStore.cpp)
    target_link_libraries(SenTwinHubApplicationTests PRIVATE
        spdlog::spdlog
        nlohmann_json::nlohmann_json
        $<IF:$<TARGET_EXISTS:MINIZIP::minizip>,MINIZIP::minizip,MINIZIP::minizipstatic>
        bcrypt)
    add_test(NAME SenTwinHubApplicationTests
        COMMAND SenTwinHubApplicationTests)

    add_executable(SenTwinEditorLaunchServiceTests
        tests/hub/EditorLaunchServiceTests.cpp
        src/hub/EditorLaunchService.cpp
        src/hub/EditorInstallation.cpp
        src/core/ProjectContext.cpp)
    add_test(NAME SenTwinEditorLaunchServiceTests
        COMMAND SenTwinEditorLaunchServiceTests)

    add_executable(SenTwinHubTaskQueueTests
        tests/hub/HubTaskQueueTests.cpp
        src/hub/HubTaskQueue.cpp)
    add_test(NAME SenTwinHubTaskQueueTests COMMAND SenTwinHubTaskQueueTests)

    add_executable(SenTwinHubErrorPresenterTests
        tests/hub/HubErrorPresenterTests.cpp
        src/hub/HubErrorPresenter.cpp
        src/hub/EditorLaunchService.cpp
        src/hub/EditorInstallation.cpp
        src/core/ProjectLoader.cpp
        src/core/ProjectDescriptor.cpp
        src/core/ProjectContext.cpp
        src/core/Log.cpp)
    target_link_libraries(SenTwinHubErrorPresenterTests PRIVATE
        nlohmann_json::nlohmann_json
        spdlog::spdlog)
    add_test(NAME SenTwinHubErrorPresenterTests COMMAND SenTwinHubErrorPresenterTests)

    add_executable(SenTwinHubPlatformShellTests
        tests/hub/HubPlatformShellTests.cpp
        src/hub/HubPlatformShell.cpp)
    add_test(NAME SenTwinHubPlatformShellTests
        COMMAND SenTwinHubPlatformShellTests)

    add_executable(SenTwinOpenExistingProjectJobTests
        tests/hub/OpenExistingProjectJobTests.cpp
        src/hub/OpenExistingProjectJob.cpp
        src/core/Log.cpp
        src/core/ProjectLoader.cpp
        src/core/ProjectDescriptor.cpp
        src/core/ProjectContext.cpp)
    target_link_libraries(SenTwinOpenExistingProjectJobTests PRIVATE
        nlohmann_json::nlohmann_json
        spdlog::spdlog)
    add_test(NAME SenTwinOpenExistingProjectJobTests
        COMMAND SenTwinOpenExistingProjectJobTests)

    add_executable(SenTwinProjectTemplateCatalogTests
        tests/hub/ProjectTemplateCatalogTests.cpp
        src/hub/ProjectTemplateCatalog.cpp)
    target_link_libraries(SenTwinProjectTemplateCatalogTests PRIVATE
        nlohmann_json::nlohmann_json)
    add_test(NAME SenTwinProjectTemplateCatalogTests
        COMMAND SenTwinProjectTemplateCatalogTests)

    add_executable(SenTwinHubProjectCreationJobTests
        tests/hub/ProjectCreationJobTests.cpp
        src/hub/ProjectCreationJob.cpp
        src/core/Log.cpp
        src/core/ProjectCreationService.cpp
        src/core/ProjectLoader.cpp
        src/core/ProjectDescriptor.cpp
        src/core/ProjectContext.cpp)
    target_link_libraries(SenTwinHubProjectCreationJobTests PRIVATE
        nlohmann_json::nlohmann_json
        spdlog::spdlog)
    add_test(NAME SenTwinHubProjectCreationJobTests
        COMMAND SenTwinHubProjectCreationJobTests)

    add_executable(SenTwinHubProjectViewModelTests
        tests/hub/HubProjectViewModelTests.cpp
        src/hub/HubProjectViewModel.cpp)
    add_test(NAME SenTwinHubProjectViewModelTests
        COMMAND SenTwinHubProjectViewModelTests)

    add_executable(SenTwinHubProjectControllerTests
        tests/hub/HubProjectControllerTests.cpp
        src/hub/HubProjectController.cpp
        src/hub/HubProjectViewModel.cpp
        src/hub/ProjectValidationJob.cpp
        src/core/Log.cpp
        src/core/ProjectLoader.cpp
        src/core/ProjectContext.cpp
        src/core/RecentProjectsStore.cpp
        src/core/ProjectDescriptor.cpp)
    target_link_libraries(SenTwinHubProjectControllerTests PRIVATE
        nlohmann_json::nlohmann_json
        spdlog::spdlog)
    add_test(NAME SenTwinHubProjectControllerTests
        COMMAND SenTwinHubProjectControllerTests)

    add_executable(SenTwinHubEndToEndTests
        tests/hub/HubEndToEndTests.cpp
        src/hub/HubProjectController.cpp
        src/hub/HubProjectViewModel.cpp
        src/hub/ProjectValidationJob.cpp
        src/hub/OpenExistingProjectJob.cpp
        src/hub/EditorLaunchService.cpp
        src/hub/HubTaskQueue.cpp
        src/core/Log.cpp
        src/core/ProjectCreationService.cpp
        src/core/ProjectLoader.cpp
        src/core/ProjectContext.cpp
        src/core/RecentProjectsStore.cpp
        src/core/ProjectDescriptor.cpp)
    target_link_libraries(SenTwinHubEndToEndTests PRIVATE
        nlohmann_json::nlohmann_json
        spdlog::spdlog)
    add_test(NAME SenTwinHubEndToEndTests COMMAND SenTwinHubEndToEndTests)

    add_executable(SenTwinHubMultiEditorIsolationTests
        tests/hub/HubMultiEditorIsolationTests.cpp
        src/hub/EditorInstallation.cpp
        src/hub/EditorInstallationRegistry.cpp
        src/hub/EditorInstallationScanner.cpp
        src/hub/EditorManifest.cpp
        src/hub/EditorVersionResolver.cpp
        src/hub/EditorLaunchService.cpp
        src/hub/EditorUninstallService.cpp
        src/core/EditorRuntimeContext.cpp
        src/core/EditorUserDataContext.cpp
        src/core/HubUserDataContext.cpp
        src/core/ProjectContext.cpp
        src/core/ProjectDescriptor.cpp
        src/core/ProjectLoader.cpp
        src/core/Log.cpp)
    target_link_libraries(SenTwinHubMultiEditorIsolationTests PRIVATE
        nlohmann_json::nlohmann_json spdlog::spdlog)
    add_test(NAME SenTwinHubMultiEditorIsolationTests
        COMMAND SenTwinHubMultiEditorIsolationTests)

    add_executable(SenTwinFormalInstallationLayoutEndToEndTests
        tests/hub/FormalInstallationLayoutEndToEndTests.cpp
        src/hub/HubRuntimeContext.cpp
        src/hub/EditorInstallation.cpp
        src/hub/EditorInstallationRegistry.cpp
        src/hub/EditorInstallationScanner.cpp
        src/hub/EditorManifest.cpp
        src/hub/EditorLaunchService.cpp
        src/core/EditorRuntimeContext.cpp
        src/core/EditorUserDataContext.cpp
        src/core/HubUserDataContext.cpp
        src/core/ProjectContext.cpp
        src/core/ProjectDescriptor.cpp
        src/core/ProjectLoader.cpp
        src/core/ProjectCreationService.cpp
        src/core/Log.cpp)
    target_link_libraries(SenTwinFormalInstallationLayoutEndToEndTests PRIVATE
        nlohmann_json::nlohmann_json spdlog::spdlog)
    add_test(NAME SenTwinFormalInstallationLayoutEndToEndTests
        COMMAND SenTwinFormalInstallationLayoutEndToEndTests)

    add_executable(SenTwinProjectValidationJobTests
        tests/hub/ProjectValidationJobTests.cpp
        src/hub/ProjectValidationJob.cpp
        src/core/Log.cpp
        src/core/ProjectContext.cpp
        src/core/ProjectDescriptor.cpp
        src/core/ProjectLoader.cpp)
    target_link_libraries(SenTwinProjectValidationJobTests PRIVATE
        nlohmann_json::nlohmann_json
        spdlog::spdlog)
    add_test(NAME SenTwinProjectValidationJobTests
        COMMAND SenTwinProjectValidationJobTests)

    add_executable(SenTwinRuntimeContextTests
        tests/core/RuntimeContextTests.cpp
        src/core/EditorRuntimeContext.cpp
        src/core/ProjectContext.cpp)
    add_test(NAME SenTwinRuntimeContextTests COMMAND SenTwinRuntimeContextTests)

    add_executable(SenTwinPlatformShellTests
        tests/core/PlatformShellTests.cpp
        src/core/PlatformShell.cpp)
    if(WIN32)
        target_link_libraries(SenTwinPlatformShellTests PRIVATE shell32)
    endif()
    add_test(NAME SenTwinPlatformShellTests COMMAND SenTwinPlatformShellTests)

    add_executable(SenTwinDotNetHostTests
        tests/runtime/DotNetHostTests.cpp src/scene/ScriptComponent.cpp)
    target_link_libraries(SenTwinDotNetHostTests PRIVATE SenTwinDotNetHost)
    if(WIN32)
        add_custom_command(TARGET SenTwinDotNetHostTests POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${SENTWIN_DOTNET_HOST_NATIVE_DIR}/${SENTWIN_NETHOST_RUNTIME_FILENAME}"
                "$<TARGET_FILE_DIR:SenTwinDotNetHostTests>"
            COMMENT "Deploying nethost next to SenTwinDotNetHostTests"
            VERBATIM)
    endif()
    target_compile_definitions(SenTwinDotNetHostTests PRIVATE
        SENTWIN_TEST_EDITOR_EXECUTABLE="$<TARGET_FILE:SenTwinEditor>"
        SENTWIN_TEST_DOTNET_ROOT="${SENTWIN_DEVELOPMENT_DOTNET_ROOT}"
        SENTWIN_TEST_HOSTFXR_PATH="${SENTWIN_DEVELOPMENT_HOSTFXR_PATH}"
        SENTWIN_TEST_MANAGED_ROOT="${CMAKE_SOURCE_DIR}/managed/SenTwin.ScriptHost/bin/$<CONFIG>/net10.0"
        SENTWIN_TEST_SCRIPT_ASSEMBLY="${CMAKE_SOURCE_DIR}/managed/SenTwin.ScriptTests/bin/$<CONFIG>/net10.0/SenTwin.ScriptTests.dll")
    target_link_libraries(SenTwinDotNetHostTests PRIVATE glm::glm)
    add_test(NAME SenTwinManagedRuntimeFixture
        COMMAND "${CMAKE_COMMAND}" --build "${CMAKE_BINARY_DIR}"
            --config "$<IF:$<BOOL:$<CONFIG>>,$<CONFIG>,Debug>"
            --target SenTwinManaged)
    set_tests_properties(SenTwinManagedRuntimeFixture PROPERTIES
        FIXTURES_SETUP SenTwinManagedRuntime)
    add_test(NAME SenTwinDotNetHostTests COMMAND SenTwinDotNetHostTests)
    set_tests_properties(SenTwinDotNetHostTests PROPERTIES
        FIXTURES_REQUIRED SenTwinManagedRuntime)
    add_test(NAME SenTwinDotNetHostAbiMismatchTests
        COMMAND SenTwinDotNetHostTests --abi-mismatch)
    set_tests_properties(SenTwinDotNetHostAbiMismatchTests PROPERTIES
        FIXTURES_REQUIRED SenTwinManagedRuntime TIMEOUT 30)

    add_executable(SenTwinNativeManagedBridgeAbiTests
        tests/runtime/NativeManagedBridgeAbiTests.cpp)
    target_link_libraries(SenTwinNativeManagedBridgeAbiTests
        PRIVATE SenTwinDotNetHost)
    add_test(NAME SenTwinNativeManagedBridgeAbiTests
        COMMAND SenTwinNativeManagedBridgeAbiTests)

    if(TARGET SenTwinPlayerSceneServices AND SENTWIN_DOTNET_EXECUTABLE)
        add_executable(SenTwinLocalLightScriptTests tests/runtime/LocalLightScriptTests.cpp
            src/scene/SceneRestoreTransaction.cpp src/editor/PlayModeIdentity.cpp)
        target_link_libraries(SenTwinLocalLightScriptTests PRIVATE SenTwinPlayerSceneServices)
        add_dependencies(SenTwinLocalLightScriptTests SenTwinManaged)
        target_compile_definitions(SenTwinLocalLightScriptTests PRIVATE
            SENTWIN_TEST_EDITOR_EXECUTABLE="$<TARGET_FILE:SenTwinEditor>"
            SENTWIN_TEST_DOTNET_ROOT="${SENTWIN_DEVELOPMENT_DOTNET_ROOT}"
            SENTWIN_TEST_HOSTFXR_PATH="${SENTWIN_DEVELOPMENT_HOSTFXR_PATH}"
            SENTWIN_TEST_MANAGED_ROOT="${CMAKE_SOURCE_DIR}/managed/SenTwin.ScriptHost/bin/$<CONFIG>/net10.0"
            SENTWIN_TEST_SCRIPT_ASSEMBLY="${CMAKE_SOURCE_DIR}/managed/SenTwin.ScriptTests/bin/$<CONFIG>/net10.0/SenTwin.ScriptTests.dll")
        add_custom_command(TARGET SenTwinLocalLightScriptTests POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${SENTWIN_DOTNET_HOST_NATIVE_DIR}/${SENTWIN_NETHOST_RUNTIME_FILENAME}"
                "$<TARGET_FILE_DIR:SenTwinLocalLightScriptTests>" VERBATIM)
        add_test(NAME SenTwinLocalLightScriptTests COMMAND SenTwinLocalLightScriptTests)
        set_tests_properties(SenTwinLocalLightScriptTests PROPERTIES FIXTURES_REQUIRED SenTwinManagedRuntime TIMEOUT 120)
    endif()

    add_executable(SenTwinProjectLoaderTests
        tests/core/ProjectLoaderTests.cpp
        src/core/Log.cpp
        src/core/ProjectContext.cpp
        src/core/ProjectDescriptor.cpp
        src/core/ProjectLoader.cpp)
    target_link_libraries(SenTwinProjectLoaderTests
        PRIVATE nlohmann_json::nlohmann_json spdlog::spdlog)
    add_test(NAME SenTwinProjectLoaderTests COMMAND SenTwinProjectLoaderTests)

    add_executable(SenTwinProjectCreationServiceTests
        tests/core/ProjectCreationServiceTests.cpp
        src/core/Log.cpp
        src/core/ProjectContext.cpp
        src/core/ProjectDescriptor.cpp
        src/core/ProjectLoader.cpp
        src/core/ProjectCreationService.cpp)
    target_link_libraries(SenTwinProjectCreationServiceTests
        PRIVATE nlohmann_json::nlohmann_json spdlog::spdlog)
    add_test(NAME SenTwinProjectCreationServiceTests
        COMMAND SenTwinProjectCreationServiceTests)

    add_executable(SenTwinEditorCommandLineTests
        tests/core/EditorCommandLineTests.cpp
        src/core/EditorCommandLine.cpp)
    add_test(NAME SenTwinEditorCommandLineTests
        COMMAND SenTwinEditorCommandLineTests)

    add_executable(SenTwinEditorStartupProgressTests tests/hub/EditorStartupProgressTests.cpp src/core/EditorStartupProgress.cpp)
    target_link_libraries(SenTwinEditorStartupProgressTests PRIVATE nlohmann_json::nlohmann_json Threads::Threads)
    add_test(NAME SenTwinEditorStartupProgressTests COMMAND SenTwinEditorStartupProgressTests)
    add_executable(SenTwinHubStartupWindowTests tests/hub/HubStartupWindowTests.cpp src/hub/HubStartupWindow.cpp src/hub/HubTheme.cpp)
    target_link_libraries(SenTwinHubStartupWindowTests PRIVATE imgui::imgui)
    target_compile_definitions(SenTwinHubStartupWindowTests PRIVATE SENTWIN_TEST_SOURCE_ROOT="${CMAKE_SOURCE_DIR}")
    if(WIN32)
        target_sources(SenTwinHubStartupWindowTests PRIVATE src/core/EditorStartupProgress.cpp)
        target_link_libraries(SenTwinHubStartupWindowTests PRIVATE gdiplus nlohmann_json::nlohmann_json Threads::Threads)
    endif()
    add_test(NAME SenTwinHubStartupWindowTests COMMAND SenTwinHubStartupWindowTests)

    add_executable(SenTwinEditorStartupProjectSelectorTests
        tests/core/EditorStartupProjectSelectorTests.cpp
        src/core/Log.cpp
        src/core/ProjectContext.cpp
        src/core/ProjectDescriptor.cpp
        src/core/ProjectLoader.cpp
        src/core/EditorStartupProjectSelector.cpp)
    target_link_libraries(SenTwinEditorStartupProjectSelectorTests
        PRIVATE nlohmann_json::nlohmann_json spdlog::spdlog)
    add_test(NAME SenTwinEditorStartupProjectSelectorTests
        COMMAND SenTwinEditorStartupProjectSelectorTests)

    add_executable(SenTwinEditorUserDataContextTests
        tests/core/EditorUserDataContextTests.cpp
        src/core/EditorRuntimeContext.cpp
        src/core/ProjectContext.cpp
        src/core/EditorUserDataContext.cpp)
    add_test(NAME SenTwinEditorUserDataContextTests
        COMMAND SenTwinEditorUserDataContextTests)

    add_executable(SenTwinHubUserDataContextTests
        tests/core/HubUserDataContextTests.cpp
        src/core/HubUserDataContext.cpp)
    add_test(NAME SenTwinHubUserDataContextTests
        COMMAND SenTwinHubUserDataContextTests)

    add_executable(SenTwinRecentProjectsStoreTests
        tests/core/RecentProjectsStoreTests.cpp
        src/core/Log.cpp
        src/core/ProjectContext.cpp
        src/core/ProjectDescriptor.cpp
        src/core/ProjectLoader.cpp
        src/core/RecentProjectsStore.cpp)
    target_link_libraries(SenTwinRecentProjectsStoreTests
        PRIVATE nlohmann_json::nlohmann_json spdlog::spdlog)
    add_test(NAME SenTwinRecentProjectsStoreTests
        COMMAND SenTwinRecentProjectsStoreTests)

    add_executable(SenTwinProjectIsolationTests
        tests/core/ProjectIsolationTests.cpp
        src/assets/AssetUuid.cpp
        src/core/Log.cpp
        src/core/ProjectContext.cpp
        src/core/ProjectDescriptor.cpp
        src/core/ProjectLoader.cpp
        src/core/ProjectSettingsService.cpp
        src/editor/EditorSceneSession.cpp
        src/assets/MaterialAssetSerializer.cpp
        src/assets/registry/AssetRegistryEntry.cpp
        src/assets/registry/AssetRegistry.cpp
        src/assets/registry/AssetRegistryScanner.cpp)
    target_sources(SenTwinProjectIsolationTests PRIVATE
        src/assets/prefab/PrefabAssetIdentity.cpp
        src/assets/input/InputActionAssetIdentity.cpp)
    target_include_directories(SenTwinProjectIsolationTests PRIVATE src)
    target_link_libraries(SenTwinProjectIsolationTests PRIVATE
        nlohmann_json::nlohmann_json glm::glm spdlog::spdlog)
    add_test(NAME SenTwinProjectIsolationTests
        COMMAND SenTwinProjectIsolationTests)

    add_executable(SenTwinMaterialAssetWorkflowTests
        tests/assets/MaterialAssetWorkflowTests.cpp
        src/editor/MaterialAssetEditCoordinator.cpp
        src/editor/MaterialAssetCreationService.cpp
        src/assets/material/CpuMaterialAsset.cpp
        src/assets/MaterialAssetSerializer.cpp src/assets/AssetUuid.cpp
        src/core/ProjectContext.cpp
        src/assets/registry/AssetRegistryEntry.cpp src/assets/registry/AssetRegistry.cpp
        src/assets/registry/AssetRegistryScanner.cpp
        src/assets/prefab/PrefabAssetIdentity.cpp src/assets/input/InputActionAssetIdentity.cpp)
    target_include_directories(SenTwinMaterialAssetWorkflowTests PRIVATE src)
    target_link_libraries(SenTwinMaterialAssetWorkflowTests PRIVATE nlohmann_json::nlohmann_json glm::glm)
    add_test(NAME SenTwinMaterialAssetWorkflowTests COMMAND SenTwinMaterialAssetWorkflowTests)

    add_executable(SenTwinMaterialInspectorWorkflowTests
        tests/editor/MaterialInspectorWorkflowTests.cpp
        src/editor/MaterialAssetEditCoordinator.cpp
        src/editor/MaterialTextureReference.cpp
        src/assets/MaterialAssetSerializer.cpp
        src/assets/material/CpuMaterialAsset.cpp)
    target_include_directories(SenTwinMaterialInspectorWorkflowTests PRIVATE src)
    target_link_libraries(SenTwinMaterialInspectorWorkflowTests PRIVATE glm::glm nlohmann_json::nlohmann_json)
    add_test(NAME SenTwinMaterialInspectorWorkflowTests COMMAND SenTwinMaterialInspectorWorkflowTests)

    add_executable(SenTwinProjectSettingsServiceTests
        tests/core/ProjectSettingsServiceTests.cpp
        src/core/ProjectContext.cpp
        src/core/ProjectSettingsService.cpp)
    target_include_directories(SenTwinProjectSettingsServiceTests PRIVATE src)
    target_link_libraries(SenTwinProjectSettingsServiceTests PRIVATE
        nlohmann_json::nlohmann_json)
    add_test(NAME SenTwinProjectSettingsServiceTests
        COMMAND SenTwinProjectSettingsServiceTests)

    add_executable(SenTwinBuildSettingsServiceTests
        tests/core/BuildSettingsServiceTests.cpp
        src/core/BuildSettingsService.cpp
        src/core/ProjectContext.cpp
        src/assets/AssetUuid.cpp
        src/assets/registry/AssetRegistryEntry.cpp
        src/assets/registry/AssetRegistry.cpp
        src/assets/registry/AssetRegistryScanner.cpp
        src/assets/prefab/PrefabAssetIdentity.cpp
        src/assets/input/InputActionAssetIdentity.cpp
        src/assets/MaterialAssetSerializer.cpp)
    target_include_directories(SenTwinBuildSettingsServiceTests PRIVATE src)
    target_link_libraries(SenTwinBuildSettingsServiceTests PRIVATE
        nlohmann_json::nlohmann_json glm::glm)
    add_test(NAME SenTwinBuildSettingsServiceTests COMMAND SenTwinBuildSettingsServiceTests)

    add_executable(SenTwinBuildSettingsWindowTests
        tests/editor/BuildSettingsWindowTests.cpp
        src/editor/BuildSettingsWindowModel.cpp
        src/core/BuildSettingsService.cpp
        src/core/ProjectContext.cpp
        src/assets/AssetUuid.cpp
        src/assets/registry/AssetRegistryEntry.cpp
        src/assets/registry/AssetRegistry.cpp)
    target_include_directories(SenTwinBuildSettingsWindowTests PRIVATE src)
    target_link_libraries(SenTwinBuildSettingsWindowTests PRIVATE nlohmann_json::nlohmann_json)
    add_test(NAME SenTwinBuildSettingsWindowTests COMMAND SenTwinBuildSettingsWindowTests)

    add_executable(SenTwinPlayerBuildPreflightTests
        tests/build/PlayerBuildPreflightTests.cpp
        src/build/PlayerBuildPreflight.cpp
        src/core/BuildSettingsService.cpp
        src/core/ProjectContext.cpp
        src/core/ProjectDescriptor.cpp
        src/assets/AssetUuid.cpp
        src/assets/registry/AssetRegistryEntry.cpp
        src/assets/registry/AssetRegistry.cpp
        src/assets/artifact/ArtifactHeader.cpp
        src/assets/MaterialAssetSerializer.cpp
        src/assets/input/InputActionAssetSerializer.cpp
        src/input/InputActionRuntime.cpp
        src/input/InputDeviceState.cpp)
    target_include_directories(SenTwinPlayerBuildPreflightTests PRIVATE src)
    target_link_libraries(SenTwinPlayerBuildPreflightTests PRIVATE nlohmann_json::nlohmann_json glm::glm)
    if(WIN32)
        target_link_libraries(SenTwinPlayerBuildPreflightTests PRIVATE bcrypt)
    endif()
    add_test(NAME SenTwinPlayerBuildPreflightTests COMMAND SenTwinPlayerBuildPreflightTests)

    add_executable(SenTwinRuntimeServiceBoundaryTests
        tests/runtime/RuntimeServiceBoundaryTests.cpp
        src/core/ProjectContext.cpp
        src/input/InputRouter.cpp
        src/input/InputDeviceState.cpp)
    target_include_directories(SenTwinRuntimeServiceBoundaryTests PRIVATE src ${Vulkan_INCLUDE_DIRS})
    target_link_libraries(SenTwinRuntimeServiceBoundaryTests PRIVATE SenTwinRuntimeHostServices glm::glm)
    target_compile_definitions(SenTwinRuntimeServiceBoundaryTests PRIVATE SENTWIN_SOURCE_ROOT="${CMAKE_SOURCE_DIR}")
    add_test(NAME SenTwinRuntimeServiceBoundaryTests COMMAND SenTwinRuntimeServiceBoundaryTests)

    add_executable(SenTwinProjectStartupEndToEndTests
        tests/core/ProjectStartupEndToEndTests.cpp
        src/core/Log.cpp
        src/core/EditorCommandLine.cpp
        src/core/EditorStartupProjectSelector.cpp
        src/core/ProjectContext.cpp
        src/core/ProjectDescriptor.cpp
        src/core/ProjectLoader.cpp
        src/core/RecentProjectsStore.cpp)
    target_include_directories(SenTwinProjectStartupEndToEndTests PRIVATE src)
    target_link_libraries(SenTwinProjectStartupEndToEndTests PRIVATE
        nlohmann_json::nlohmann_json spdlog::spdlog)
    add_test(NAME SenTwinProjectStartupEndToEndTests
        COMMAND SenTwinProjectStartupEndToEndTests)

    add_executable(SenTwinGameObjectTests
        tests/scene/GameObjectTests.cpp
        src/scene/GameObjectId.cpp
        src/scene/GameObject.cpp
    )
    add_test(NAME SenTwinGameObjectTests COMMAND SenTwinGameObjectTests)

    add_executable(SenTwinTransformHierarchyTests
        tests/scene/TransformHierarchyTests.cpp
        src/scene/GameObjectId.cpp
        src/scene/GameObject.cpp
        src/scene/Transform.cpp
        src/scene/TransformComponent.cpp
        src/scene/GameObjectHierarchy.cpp
    )
    target_link_libraries(SenTwinTransformHierarchyTests PRIVATE glm::glm)
    add_test(
        NAME SenTwinTransformHierarchyTests
        COMMAND SenTwinTransformHierarchyTests)

    add_executable(SenTwinGameObjectContainerTests
        tests/scene/GameObjectContainerTests.cpp
        src/scene/GameObjectId.cpp
        src/scene/GameObject.cpp
        src/scene/Transform.cpp
        src/scene/TransformComponent.cpp
        src/scene/MeshRendererComponent.cpp
        src/scene/CameraComponent.cpp
        src/scene/DirectionalLightComponent.cpp
        src/scene/GameObjectHierarchy.cpp
        src/scene/GameObjectContainer.cpp
    )
    target_link_libraries(SenTwinGameObjectContainerTests PRIVATE glm::glm)
    add_test(
        NAME SenTwinGameObjectContainerTests
        COMMAND SenTwinGameObjectContainerTests)

    add_executable(SenTwinGameObjectSubtreeSnapshotCloneTests
        tests/scene/GameObjectSubtreeSnapshotCloneTests.cpp
        src/scene/GameObjectId.cpp
        src/scene/Transform.cpp
        src/scene/GameObjectSubtreeSnapshotClone.cpp
        src/scene/ComponentSnapshot.cpp
        src/scene/BehaviorComponent.cpp
        src/scene/ScriptComponent.cpp
        src/scene/CameraComponent.cpp
        src/scene/DirectionalLightComponent.cpp
        src/scene/MeshRendererComponent.cpp
        src/scene/ModelComponent.cpp
        src/scene/TransformComponent.cpp
    )
    target_include_directories(
        SenTwinGameObjectSubtreeSnapshotCloneTests PRIVATE src)
    target_link_libraries(
        SenTwinGameObjectSubtreeSnapshotCloneTests PRIVATE glm::glm)
    add_test(
        NAME SenTwinGameObjectSubtreeSnapshotCloneTests
        COMMAND SenTwinGameObjectSubtreeSnapshotCloneTests)

    add_executable(SenTwinEditorSelectionTests
        tests/editor/EditorSelectionTests.cpp
        src/editor/EditorSelection.cpp
        src/scene/GameObjectId.cpp
    )
    add_test(
        NAME SenTwinEditorSelectionTests
        COMMAND SenTwinEditorSelectionTests)

    add_executable(SenTwinHierarchyInteractionTests
        tests/editor/HierarchyInteractionTests.cpp
        src/editor/EditorSelection.cpp src/scene/GameObjectId.cpp)
    target_include_directories(SenTwinHierarchyInteractionTests PRIVATE src)
    add_test(NAME SenTwinHierarchyInteractionTests COMMAND SenTwinHierarchyInteractionTests)

    add_executable(SenTwinEditorProjectLifecycleTests
        tests/editor/EditorProjectLifecycleTests.cpp
        src/editor/EditorProjectLifecycle.cpp
        src/core/Log.cpp
        src/core/ProjectContext.cpp
        src/core/ProjectDescriptor.cpp
        src/core/ProjectLoader.cpp)
    target_include_directories(
        SenTwinEditorProjectLifecycleTests PRIVATE src)
    target_link_libraries(SenTwinEditorProjectLifecycleTests PRIVATE
        nlohmann_json::nlohmann_json spdlog::spdlog)
    add_test(NAME SenTwinEditorProjectLifecycleTests
        COMMAND SenTwinEditorProjectLifecycleTests)

    add_executable(SenTwinEditorInspectorModelTests
        tests/editor/EditorInspectorModelTests.cpp
        src/editor/EditorInspectorModel.cpp
        src/scene/CameraComponent.cpp
        src/scene/DirectionalLightComponent.cpp
    )
    target_include_directories(
        SenTwinEditorInspectorModelTests PRIVATE src)
    target_link_libraries(
        SenTwinEditorInspectorModelTests PRIVATE glm::glm)
    add_test(
        NAME SenTwinEditorInspectorModelTests
        COMMAND SenTwinEditorInspectorModelTests)

    add_executable(SenTwinComponentPropertyTests
        tests/scene/ComponentPropertyTests.cpp
        src/scene/ComponentProperty.cpp)
    target_include_directories(SenTwinComponentPropertyTests PRIVATE src)
    target_link_libraries(SenTwinComponentPropertyTests PRIVATE glm::glm)
    add_test(NAME SenTwinComponentPropertyTests
        COMMAND SenTwinComponentPropertyTests)

    add_executable(SenTwinEditorTransformEditTransactionTests
        tests/editor/EditorTransformEditTransactionTests.cpp
        src/editor/EditorTransformEditTransaction.cpp
        src/scene/GameObjectId.cpp
        src/scene/Transform.cpp
    )
    target_include_directories(
        SenTwinEditorTransformEditTransactionTests PRIVATE src)
    target_link_libraries(
        SenTwinEditorTransformEditTransactionTests PRIVATE glm::glm)
    add_test(
        NAME SenTwinEditorTransformEditTransactionTests
        COMMAND SenTwinEditorTransformEditTransactionTests)

    add_executable(SenTwinEditorCommandStackTests
        tests/editor/EditorCommandStackTests.cpp
        src/editor/EditorCommandStack.cpp
        src/editor/EditorTransaction.cpp
    )
    target_include_directories(
        SenTwinEditorCommandStackTests PRIVATE src)
    add_test(
        NAME SenTwinEditorCommandStackTests
        COMMAND SenTwinEditorCommandStackTests)

    add_executable(SenTwinTransformInspectorCommandTests
        tests/editor/TransformInspectorCommandTests.cpp
        src/editor/EditorCommandStack.cpp
        src/editor/EditorTransaction.cpp
        src/editor/TransformCommand.cpp
        src/scene/GameObjectId.cpp
        src/scene/Transform.cpp
    )
    target_include_directories(
        SenTwinTransformInspectorCommandTests PRIVATE src)
    target_link_libraries(
        SenTwinTransformInspectorCommandTests PRIVATE glm::glm)
    add_test(
        NAME SenTwinTransformInspectorCommandTests
        COMMAND SenTwinTransformInspectorCommandTests)

    add_executable(SenTwinGameObjectPropertyCommandTests
        tests/editor/GameObjectPropertyCommandTests.cpp
        src/editor/EditorCommandStack.cpp
        src/editor/EditorTransaction.cpp
        src/editor/GameObjectPropertyCommands.cpp
        src/scene/GameObjectId.cpp
        src/scene/GameObject.cpp
        src/scene/Transform.cpp
        src/scene/TransformComponent.cpp
        src/scene/GameObjectHierarchy.cpp
        src/scene/GameObjectContainer.cpp
    )
    target_include_directories(
        SenTwinGameObjectPropertyCommandTests PRIVATE src)
    target_link_libraries(
        SenTwinGameObjectPropertyCommandTests PRIVATE glm::glm)
    add_test(
        NAME SenTwinGameObjectPropertyCommandTests
        COMMAND SenTwinGameObjectPropertyCommandTests)

    add_executable(SenTwinCreateGameObjectCommandTests
        tests/editor/CreateGameObjectCommandTests.cpp
        src/editor/EditorCommandStack.cpp
        src/editor/CreateGameObjectCommand.cpp
        src/scene/GameObjectId.cpp
        src/scene/Transform.cpp
    )
    target_include_directories(
        SenTwinCreateGameObjectCommandTests PRIVATE src)
    target_link_libraries(
        SenTwinCreateGameObjectCommandTests PRIVATE glm::glm)
    add_test(
        NAME SenTwinCreateGameObjectCommandTests
        COMMAND SenTwinCreateGameObjectCommandTests)

    add_executable(SenTwinDeleteGameObjectCommandTests
        tests/editor/DeleteGameObjectCommandTests.cpp
        src/editor/EditorCommandStack.cpp
        src/editor/DeleteGameObjectCommand.cpp
        src/scene/GameObjectId.cpp
        src/scene/Transform.cpp
    )
    target_include_directories(
        SenTwinDeleteGameObjectCommandTests PRIVATE src)
    target_link_libraries(
        SenTwinDeleteGameObjectCommandTests PRIVATE glm::glm)
    add_test(
        NAME SenTwinDeleteGameObjectCommandTests
        COMMAND SenTwinDeleteGameObjectCommandTests)

    add_executable(SenTwinDuplicateGameObjectCommandTests
        tests/editor/DuplicateGameObjectCommandTests.cpp
        src/editor/EditorCommandStack.cpp
        src/editor/DuplicateGameObjectCommand.cpp
        src/scene/GameObjectSubtreeSnapshotClone.cpp
        src/scene/ComponentSnapshot.cpp
        src/scene/BehaviorComponent.cpp
        src/scene/CameraComponent.cpp
        src/scene/DirectionalLightComponent.cpp
        src/scene/MeshRendererComponent.cpp
        src/scene/ModelComponent.cpp
        src/scene/TransformComponent.cpp
        src/scene/ModelRuntimeResourceReferences.cpp
        src/scene/GameObjectId.cpp
        src/scene/Transform.cpp
    )
    target_include_directories(
        SenTwinDuplicateGameObjectCommandTests PRIVATE src)
    target_link_libraries(
        SenTwinDuplicateGameObjectCommandTests PRIVATE glm::glm)
    add_test(
        NAME SenTwinDuplicateGameObjectCommandTests
        COMMAND SenTwinDuplicateGameObjectCommandTests)

    add_executable(SenTwinReparentGameObjectCommandTests
        tests/editor/ReparentGameObjectCommandTests.cpp
        src/editor/EditorCommandStack.cpp
        src/editor/ReparentGameObjectCommand.cpp
        src/scene/GameObjectId.cpp
        src/scene/GameObject.cpp
        src/scene/Transform.cpp
        src/scene/TransformComponent.cpp
        src/scene/GameObjectHierarchy.cpp
        src/scene/GameObjectContainer.cpp
    )
    target_include_directories(
        SenTwinReparentGameObjectCommandTests PRIVATE src)
    target_link_libraries(
        SenTwinReparentGameObjectCommandTests PRIVATE glm::glm nlohmann_json::nlohmann_json)
    add_test(
        NAME SenTwinReparentGameObjectCommandTests
        COMMAND SenTwinReparentGameObjectCommandTests)

    add_executable(SenTwinScenePickingPolicyTests
        tests/editor/ScenePickingPolicyTests.cpp)
    target_include_directories(
        SenTwinScenePickingPolicyTests PRIVATE src)
    add_test(
        NAME SenTwinScenePickingPolicyTests
        COMMAND SenTwinScenePickingPolicyTests)

    add_executable(SenTwinEditorTaskViewModelTests
        tests/editor/EditorTaskViewModelTests.cpp
        src/editor/EditorTaskViewModel.cpp)
    target_include_directories(
        SenTwinEditorTaskViewModelTests PRIVATE src)
    add_test(
        NAME SenTwinEditorTaskViewModelTests
        COMMAND SenTwinEditorTaskViewModelTests)

    add_executable(SenTwinEditorPickerTests
        tests/editor/EditorPickerTests.cpp
        src/editor/EditorPicker.cpp
        src/editor/EditorTheme.cpp)
    target_include_directories(SenTwinEditorPickerTests PRIVATE src)
    target_link_libraries(SenTwinEditorPickerTests PRIVATE imgui::imgui)
    add_test(NAME SenTwinEditorPickerTests COMMAND SenTwinEditorPickerTests)

    add_executable(SenTwinEditorThemeTests
        tests/editor/EditorThemeTests.cpp
        src/editor/EditorTheme.cpp)
    target_include_directories(SenTwinEditorThemeTests PRIVATE src)
    target_link_libraries(SenTwinEditorThemeTests PRIVATE imgui::imgui)
    add_test(NAME SenTwinEditorThemeTests COMMAND SenTwinEditorThemeTests)

    add_executable(SenTwinEditorChromeTests
        tests/editor/EditorChromeTests.cpp
        src/editor/EditorBackgroundTasksPanel.cpp
        src/editor/EditorIconAtlas.cpp
        src/editor/EditorPlaybackToolbar.cpp
        src/editor/EditorTaskViewModel.cpp
        src/editor/EditorTheme.cpp)
    target_include_directories(SenTwinEditorChromeTests PRIVATE src)
    target_link_libraries(SenTwinEditorChromeTests PRIVATE imgui::imgui)
    add_test(NAME SenTwinEditorChromeTests COMMAND SenTwinEditorChromeTests)

    add_executable(SenTwinProjectDiagnosticsPanelTests
        tests/editor/ProjectDiagnosticsPanelTests.cpp
        src/editor/ProjectDiagnosticsPanel.cpp
        src/editor/EditorTheme.cpp)
    target_include_directories(SenTwinProjectDiagnosticsPanelTests PRIVATE src)
    target_link_libraries(SenTwinProjectDiagnosticsPanelTests PRIVATE imgui::imgui)
    add_test(NAME SenTwinProjectDiagnosticsPanelTests COMMAND SenTwinProjectDiagnosticsPanelTests)
    add_executable(SenTwinProfilerPanelTests tests/editor/ProfilerPanelTests.cpp src/editor/ProfilerPanel.cpp src/editor/EditorTheme.cpp)
    target_include_directories(SenTwinProfilerPanelTests PRIVATE src)
    target_link_libraries(SenTwinProfilerPanelTests PRIVATE imgui::imgui nlohmann_json::nlohmann_json)
    add_test(NAME SenTwinProfilerPanelTests COMMAND SenTwinProfilerPanelTests)
    add_executable(SenTwinProfilerModelTests tests/editor/ProfilerModelTests.cpp)
    target_include_directories(SenTwinProfilerModelTests PRIVATE src)
    target_link_libraries(SenTwinProfilerModelTests PRIVATE nlohmann_json::nlohmann_json)
    add_test(NAME SenTwinProfilerModelTests COMMAND SenTwinProfilerModelTests)

    add_executable(SenTwinHierarchyPresentationTests
        tests/editor/HierarchyPresentationTests.cpp
        src/editor/HierarchyPresentation.cpp
        src/editor/EditorTheme.cpp)
    target_include_directories(SenTwinHierarchyPresentationTests PRIVATE src)
    target_link_libraries(SenTwinHierarchyPresentationTests PRIVATE imgui::imgui)
    add_test(NAME SenTwinHierarchyPresentationTests COMMAND SenTwinHierarchyPresentationTests)

    add_executable(SenTwinSelectionOutlineTests
        tests/editor/SelectionOutlineTests.cpp src/scene/GameObjectId.cpp)
    target_include_directories(SenTwinSelectionOutlineTests PRIVATE src)
    add_test(NAME SenTwinSelectionOutlineTests COMMAND SenTwinSelectionOutlineTests)

    add_executable(SenTwinModelAssetDropTests
        tests/editor/ModelAssetDropTests.cpp src/scene/GameObjectId.cpp)
    target_include_directories(SenTwinModelAssetDropTests PRIVATE src)
    target_link_libraries(SenTwinModelAssetDropTests PRIVATE glm::glm SenTwinCoordinateQueries)
    add_test(NAME SenTwinModelAssetDropTests COMMAND SenTwinModelAssetDropTests)

    add_executable(SenTwinEditorConsoleTests
        tests/editor/EditorConsoleTests.cpp
        src/editor/EditorConsole.cpp
        src/editor/EditorTheme.cpp
        src/core/Log.cpp)
    target_include_directories(SenTwinEditorConsoleTests PRIVATE src)
    target_link_libraries(SenTwinEditorConsoleTests PRIVATE
        imgui::imgui spdlog::spdlog)
    if(WIN32)
        target_link_libraries(SenTwinEditorConsoleTests PRIVATE shell32)
    endif()
    add_test(NAME SenTwinEditorConsoleTests COMMAND SenTwinEditorConsoleTests)

    add_executable(SenTwinEditorSceneManagementTests
        tests/editor/EditorSceneManagementTests.cpp
        src/core/ProjectContext.cpp
        src/core/ProjectSettingsService.cpp
        src/editor/EditorSceneDocumentState.cpp
        src/editor/SceneRevisionState.cpp
        src/editor/EditorSceneSession.cpp
    )
    target_link_libraries(
        SenTwinEditorSceneManagementTests
        PRIVATE nlohmann_json::nlohmann_json)
    target_include_directories(
        SenTwinEditorSceneManagementTests PRIVATE src)
    add_test(
        NAME SenTwinEditorSceneManagementTests
        COMMAND SenTwinEditorSceneManagementTests)

    add_executable(SenTwinUIEditorPanelStateTests
        tests/editor/UIEditorPanelStateTests.cpp
        src/scene/GameObjectId.cpp)
    target_include_directories(SenTwinUIEditorPanelStateTests PRIVATE src)
    target_link_libraries(SenTwinUIEditorPanelStateTests PRIVATE imgui::imgui)
    add_test(NAME SenTwinUIEditorPanelStateTests COMMAND SenTwinUIEditorPanelStateTests)

    add_executable(SenTwinUIEditorInteractionTests
        tests/editor/UIEditorInteractionTests.cpp
        src/editor/EditorSelection.cpp
        src/scene/GameObjectId.cpp)
    target_include_directories(SenTwinUIEditorInteractionTests PRIVATE src)
    target_link_libraries(SenTwinUIEditorInteractionTests PRIVATE imgui::imgui)
    add_test(NAME SenTwinUIEditorInteractionTests COMMAND SenTwinUIEditorInteractionTests)

    add_executable(SenTwinUIEditorPreviewTests
        tests/editor/UIEditorPreviewTests.cpp
        src/input/InputDeviceState.cpp
        src/input/InputRouter.cpp
        src/editor/UIEditorPreview.cpp
        src/runtime/ui/UIRuntimeLayoutSystem.cpp
        src/runtime/ui/UIDrawCommand.cpp
        src/runtime/ui/UITextLayout.cpp
        src/runtime/ui/RuntimeFont.cpp
        src/scene/GameObjectId.cpp)
    target_include_directories(SenTwinUIEditorPreviewTests PRIVATE src ${STB_INCLUDE_DIR})
    target_compile_definitions(SenTwinUIEditorPreviewTests PRIVATE
        SENTWIN_TEST_FONT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/assets/editor/fonts")
    add_test(NAME SenTwinUIEditorPreviewTests COMMAND SenTwinUIEditorPreviewTests)

    add_executable(SenTwinRuntimeUIRotationValidationTests
        tests/rhi/RuntimeUIRotationValidationTests.cpp
        src/rhi/vulkan/ui/RuntimeUIRenderPass.cpp src/VulkanOffscreenRenderTarget.cpp src/VulkanBufferUtils.cpp
        src/runtime/ui/RuntimeFont.cpp src/scene/GameObjectId.cpp src/core/Log.cpp)
    target_include_directories(SenTwinRuntimeUIRotationValidationTests PRIVATE src ${STB_INCLUDE_DIR})
    target_link_libraries(SenTwinRuntimeUIRotationValidationTests PRIVATE Vulkan::Vulkan glfw glm::glm spdlog::spdlog)
    target_compile_definitions(SenTwinRuntimeUIRotationValidationTests PRIVATE PREVIEW_SHADER_DIR="${SHADER_BINARY_DIR}" UI_TEST_FONT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/assets/editor/fonts")
    add_dependencies(SenTwinRuntimeUIRotationValidationTests CompileShaders)
    add_test(NAME SenTwinRuntimeUIRotationValidationTests COMMAND SenTwinRuntimeUIRotationValidationTests)
    add_test(NAME SenTwinWorldUIRenderValidationTests COMMAND SenTwinRuntimeUIRotationValidationTests --world)
    if(TARGET SenTwinMockAccountPackageTests)
        add_dependencies(SenTwinMockAccountPackageTests SenTwinRuntimeUIRotationValidationTests)
    endif()
    set_tests_properties(SenTwinWorldUIRenderValidationTests PROPERTIES SKIP_RETURN_CODE 77)
    set_tests_properties(SenTwinRuntimeUIRotationValidationTests PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)

    add_executable(SenTwinPlayModeIdentityTests
        tests/editor/PlayModeIdentityTests.cpp
        src/editor/PlayModeIdentity.cpp)
    target_include_directories(SenTwinPlayModeIdentityTests PRIVATE src)
    add_test(NAME SenTwinPlayModeIdentityTests COMMAND SenTwinPlayModeIdentityTests)

    add_executable(SenTwinEditorPlayModeControllerTests
        tests/editor/EditorPlayModeControllerTests.cpp
        src/editor/EditorPlayModeController.cpp)
    target_include_directories(SenTwinEditorPlayModeControllerTests PRIVATE src)
    add_test(
        NAME SenTwinEditorPlayModeControllerTests
        COMMAND SenTwinEditorPlayModeControllerTests)

    add_executable(SenTwinPlayEnterPreflightTests
        tests/editor/PlayEnterPreflightTests.cpp
        src/editor/PlayEnterPreflight.cpp
        src/editor/EditorPlayModeController.cpp)
    target_include_directories(SenTwinPlayEnterPreflightTests PRIVATE src)
    add_test(
        NAME SenTwinPlayEnterPreflightTests
        COMMAND SenTwinPlayEnterPreflightTests)

    add_executable(SenTwinEditorHierarchyFilterTests
        tests/editor/EditorHierarchyFilterTests.cpp
        src/editor/EditorHierarchyFilter.cpp
        src/assets/core/AssetBounds.cpp
    )
    target_include_directories(
        SenTwinEditorHierarchyFilterTests PRIVATE src)
    target_link_libraries(
        SenTwinEditorHierarchyFilterTests PRIVATE glm::glm)
    add_test(
        NAME SenTwinEditorHierarchyFilterTests
        COMMAND SenTwinEditorHierarchyFilterTests)

    add_executable(SenTwinModelInstanceTests
        tests/scene/ModelInstanceTests.cpp
        tests/scene/ModelInstanceHeaderCheck.cpp
        src/scene/GameObjectId.cpp
        src/scene/GameObject.cpp
        src/scene/TransformComponent.cpp
        src/scene/ModelComponent.cpp
        src/scene/ModelInstance.cpp
        src/scene/ModelInitialCoverage.cpp
        src/scene/RenderProxy.cpp
        src/scene/Transform.cpp
        src/scene/Frustum.cpp
        src/assets/core/AssetBounds.cpp
        src/assets/model/MeshVertexStreams.cpp
        src/assets/model/ModelMeshAsset.cpp
        src/assets/model/ModelAsset.cpp
        src/assets/material/CpuMaterialAsset.cpp
        src/rhi/vulkan/GpuBuffer.cpp
        src/rhi/vulkan/GpuUploadQueue.cpp
        src/rhi/vulkan/StagingBufferPool.cpp
        src/rhi/vulkan/GpuMesh.cpp
        src/rhi/vulkan/GpuMeshCache.cpp
        src/rhi/vulkan/GpuPageAllocator.cpp
        src/rhi/vulkan/VulkanBufferPagePool.cpp
        src/VulkanBufferUtils.cpp
        src/core/Log.cpp
    )
    target_link_libraries(SenTwinModelInstanceTests PRIVATE
        Vulkan::Vulkan glm::glm spdlog::spdlog)
    add_test(NAME SenTwinModelInstanceTests COMMAND SenTwinModelInstanceTests)

    get_target_property(demand_test_sources SenTwinModelInstanceTests SOURCES)
    list(REMOVE_ITEM demand_test_sources tests/scene/ModelInstanceTests.cpp)
    add_executable(SenTwinModelBindingsTests tests/rhi/ModelBindingsTests.cpp ${demand_test_sources})
    target_include_directories(SenTwinModelBindingsTests PRIVATE src)
    target_include_directories(SenTwinModelInstanceTests PRIVATE src)
    target_link_libraries(SenTwinModelBindingsTests PRIVATE Vulkan::Vulkan glm::glm spdlog::spdlog)
    add_test(NAME SenTwinModelBindingsTests COMMAND SenTwinModelBindingsTests)
    add_executable(SenTwinChunkDemandWorkingSetTests
        tests/scene/ChunkDemandWorkingSetTests.cpp
        ${demand_test_sources}
        src/rhi/vulkan/VulkanVisibilitySystem.cpp
        src/rhi/vulkan/ChunkResidencyManager.cpp
        src/rhi/vulkan/MeshletVisibility.cpp
        src/rhi/vulkan/HiZOcclusionController.cpp
        src/scene/ChunkDemandSet.cpp
        src/scene/ChunkPriorityCalculator.cpp
        src/scene/LodResidencyController.cpp
    )
    target_link_libraries(SenTwinChunkDemandWorkingSetTests PRIVATE
        Vulkan::Vulkan glm::glm spdlog::spdlog)
    add_test(NAME SenTwinChunkDemandWorkingSetTests COMMAND SenTwinChunkDemandWorkingSetTests)

    add_executable(SenTwinModelInitialCoverageTests
        tests/scene/ModelInitialCoverageTests.cpp
        src/scene/ModelInitialCoverage.cpp
    )
    add_test(
        NAME SenTwinModelInitialCoverageTests
        COMMAND SenTwinModelInitialCoverageTests)

    add_executable(SenTwinChunkPriorityCalculatorTests
        tests/scene/ChunkPriorityCalculatorTests.cpp
        src/assets/core/AssetBounds.cpp
        src/scene/Frustum.cpp
        src/scene/ChunkPriorityCalculator.cpp
    )
    target_link_libraries(
        SenTwinChunkPriorityCalculatorTests PRIVATE glm::glm)
    add_test(
        NAME SenTwinChunkPriorityCalculatorTests
        COMMAND SenTwinChunkPriorityCalculatorTests)

    add_executable(SenTwinChunkDemandSetTests
        tests/scene/ChunkDemandSetTests.cpp
        src/scene/ChunkDemandSet.cpp
    )
    add_test(
        NAME SenTwinChunkDemandSetTests
        COMMAND SenTwinChunkDemandSetTests)

    add_executable(SenTwinModelRuntimeResourceReferenceTests
        tests/scene/ModelRuntimeResourceReferenceTests.cpp
        src/scene/ModelRuntimeResourceReferences.cpp
    )
    add_executable(SenTwinFrameDiagnosticsTests tests/core/FrameDiagnosticsTests.cpp)
    add_test(NAME SenTwinFrameDiagnosticsTests COMMAND SenTwinFrameDiagnosticsTests)
    add_executable(SenTwinFrameDiagnosticsCaptureTests tests/core/FrameDiagnosticsCaptureTests.cpp)
    target_link_libraries(SenTwinFrameDiagnosticsCaptureTests PRIVATE nlohmann_json::nlohmann_json)
    add_test(NAME SenTwinFrameDiagnosticsCaptureTests COMMAND SenTwinFrameDiagnosticsCaptureTests)
    add_executable(SenTwinGpuTimestampDiagnosticsTests tests/core/GpuTimestampDiagnosticsTests.cpp)
    target_link_libraries(SenTwinGpuTimestampDiagnosticsTests PRIVATE nlohmann_json::nlohmann_json)
    add_test(NAME SenTwinGpuTimestampDiagnosticsTests COMMAND SenTwinGpuTimestampDiagnosticsTests)
    set(TIMESTAMP_TEST_SHADER "${CMAKE_CURRENT_BINARY_DIR}/tests/timestamp_work.comp.spv")
    add_custom_command(OUTPUT "${TIMESTAMP_TEST_SHADER}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/tests"
        COMMAND "${GLSLANG_VALIDATOR}" -V "${CMAKE_CURRENT_SOURCE_DIR}/tests/rhi/shaders/timestamp_work.comp" -o "${TIMESTAMP_TEST_SHADER}"
        DEPENDS tests/rhi/shaders/timestamp_work.comp VERBATIM)
    add_executable(SenTwinGpuTimestampValidationTests tests/rhi/GpuTimestampValidationTests.cpp "${TIMESTAMP_TEST_SHADER}")
    target_include_directories(SenTwinGpuTimestampValidationTests PRIVATE src)
    target_link_libraries(SenTwinGpuTimestampValidationTests PRIVATE Vulkan::Vulkan)
    target_compile_definitions(SenTwinGpuTimestampValidationTests PRIVATE TIMESTAMP_SHADER_PATH="${TIMESTAMP_TEST_SHADER}")
    add_test(NAME SenTwinGpuTimestampValidationTests COMMAND SenTwinGpuTimestampValidationTests)
    set_tests_properties(SenTwinGpuTimestampValidationTests PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
    add_executable(SenTwinInstanceBufferUpdateCacheTests tests/rhi/InstanceBufferUpdateCacheTests.cpp)
    target_link_libraries(SenTwinInstanceBufferUpdateCacheTests PRIVATE glm::glm)
    add_test(NAME SenTwinInstanceBufferUpdateCacheTests COMMAND SenTwinInstanceBufferUpdateCacheTests)
    add_executable(SenTwinIndexedCommandPreparationTests tests/rhi/IndexedCommandPreparationTests.cpp)
    target_link_libraries(SenTwinIndexedCommandPreparationTests PRIVATE Vulkan::Vulkan)
    add_test(NAME SenTwinIndexedCommandPreparationTests COMMAND SenTwinIndexedCommandPreparationTests)
    add_executable(SenTwinBatchSplitDiagnosticsTests tests/rhi/BatchSplitDiagnosticsTests.cpp)
    add_test(NAME SenTwinBatchSplitDiagnosticsTests COMMAND SenTwinBatchSplitDiagnosticsTests)
    add_test(
        NAME SenTwinModelRuntimeResourceReferenceTests
        COMMAND SenTwinModelRuntimeResourceReferenceTests)

    add_executable(SenTwinLodResidencyControllerTests
        tests/scene/LodResidencyControllerTests.cpp
        src/scene/LodResidencyController.cpp
    )
    add_test(
        NAME SenTwinLodResidencyControllerTests
        COMMAND SenTwinLodResidencyControllerTests)

    add_executable(SenTwinAssetRegistryTests
        tests/assets/AssetRegistryTests.cpp
        src/assets/AssetUuid.cpp
        src/assets/registry/AssetRegistryEntry.cpp
        src/assets/registry/AssetRegistry.cpp
        src/assets/registry/AssetRegistryScanner.cpp
        src/assets/prefab/PrefabAssetIdentity.cpp
        src/assets/input/InputActionAssetIdentity.cpp
        src/assets/registry/AssetRegistryDiff.cpp
        src/assets/registry/ArtifactRegistryScanner.cpp
        src/assets/artifact/ArtifactHeader.cpp
        src/assets/MaterialAssetSerializer.cpp
    )
    target_link_libraries(SenTwinAssetRegistryTests PRIVATE nlohmann_json::nlohmann_json glm::glm)
    add_test(NAME SenTwinAssetRegistryTests COMMAND SenTwinAssetRegistryTests)

    add_executable(SenTwinAssetImportTests
        tests/assets/AssimpMeshImporterTests.cpp
        src/assets/core/AssetBounds.cpp
        src/assets/model/MeshVertexStreams.cpp
        src/assets/model/ModelMeshAsset.cpp
        src/assets/model/ModelAsset.cpp
        src/assets/texture/TextureAsset.cpp
        src/assets/material/CpuMaterialAsset.cpp
        src/assets/import/ImportTypes.cpp
    )
    target_link_libraries(SenTwinAssetImportTests PRIVATE SenTwinAssimpImporter glm::glm)
    add_test(NAME SenTwinAssetImportTests COMMAND SenTwinAssetImportTests)

    add_executable(SenTwinTextureColorSpaceTests
        tests/assets/TextureColorSpaceTests.cpp
        src/assets/texture/TextureAsset.cpp
        src/assets/texture/DefaultTextureAssets.cpp
        src/assets/texture/TextureMipGenerator.cpp
        src/rhi/vulkan/GpuTexture.cpp
        src/rhi/vulkan/GpuUploadQueue.cpp
        src/rhi/vulkan/StagingBufferPool.cpp
        src/VulkanBufferUtils.cpp
        src/core/Log.cpp
    )
    target_link_libraries(
        SenTwinTextureColorSpaceTests
        PRIVATE Vulkan::Vulkan glfw spdlog::spdlog)
    add_test(
        NAME SenTwinTextureColorSpaceTests
        COMMAND SenTwinTextureColorSpaceTests)

    add_executable(SenTwinSurfaceNormalTests tests/math/SurfaceNormalTests.cpp)
    add_executable(SenTwinPbrLightingTests tests/math/PbrLightingTests.cpp)
    target_include_directories(SenTwinPbrLightingTests PRIVATE src)
    target_link_libraries(SenTwinPbrLightingTests PRIVATE glm::glm nlohmann_json::nlohmann_json)
    add_test(NAME SenTwinPbrLightingTests COMMAND SenTwinPbrLightingTests)
    add_executable(SenTwinViewDisplaySettingsTests tests/scene/ViewDisplaySettingsTests.cpp
        src/editor/EditorTransaction.cpp src/editor/EditorCommandStack.cpp)
    target_link_libraries(SenTwinViewDisplaySettingsTests PRIVATE SenTwinPlayerSceneServices)
    add_test(NAME SenTwinViewDisplaySettingsTests COMMAND SenTwinViewDisplaySettingsTests)
    add_executable(SenTwinViewDisplayValidationTests tests/rhi/ViewDisplayValidationTests.cpp
        src/rhi/vulkan/VulkanViewDisplaySystem.cpp src/rhi/vulkan/ui/RuntimeUIRenderPass.cpp src/VulkanOffscreenRenderTarget.cpp)
    target_link_libraries(SenTwinViewDisplayValidationTests PRIVATE SenTwinPlayerSceneServices)
    target_include_directories(SenTwinViewDisplayValidationTests PRIVATE ${STB_INCLUDE_DIR})
    target_compile_definitions(SenTwinViewDisplayValidationTests PRIVATE PREVIEW_SHADER_DIR="${SHADER_BINARY_DIR}")
    add_dependencies(SenTwinViewDisplayValidationTests CompileShaders)
    add_test(NAME SenTwinViewDisplayValidationTests COMMAND SenTwinViewDisplayValidationTests)
    set_tests_properties(SenTwinViewDisplayValidationTests PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
    target_include_directories(SenTwinSurfaceNormalTests PRIVATE src)
    target_link_libraries(SenTwinSurfaceNormalTests PRIVATE glm::glm)
    add_test(NAME SenTwinSurfaceNormalTests COMMAND SenTwinSurfaceNormalTests)

    add_executable(SenTwinModelArtifactTests
        tests/assets/ModelArtifactTests.cpp
        tests/assets/ModelPrefabImportTests.cpp
        tests/assets/MaterialProjectFileOperationTests.cpp
        src/assets/MaterialAssetSerializer.cpp
        src/editor/ProjectFileOperations.cpp
        src/core/ProjectContext.cpp
        src/editor/preview/ModelPreviewSource.cpp
        src/assets/CpuAssetCache.cpp
        src/assets/artifact/ArtifactHeader.cpp
        src/assets/artifact/ModelArtifact.cpp
        src/assets/environment/EnvironmentAsset.cpp
        src/assets/artifact/ModelContainerArtifact.cpp
        src/assets/artifact/PersistentArtifactRegistry.cpp
        src/assets/artifact/RegistryIndexVerification.cpp
        src/assets/registry/AssetRegistry.cpp
        src/assets/registry/AssetRegistryScanner.cpp
        src/assets/prefab/PrefabAssetIdentity.cpp
        src/assets/input/InputActionAssetIdentity.cpp
        src/assets/import/ModelSourceMeta.cpp
        src/assets/import/ModelImportTransaction.cpp
        src/assets/import/ModelAssetDeletionService.cpp
        src/editor/ModelImportJob.cpp
        src/assets/import/ImportTypes.cpp
        src/assets/AssetUuid.cpp
        src/assets/registry/AssetRegistryEntry.cpp
        src/assets/core/AssetBounds.cpp
        src/assets/model/MeshVertexStreams.cpp
        src/assets/model/ModelMeshAsset.cpp
        src/assets/model/ModelAsset.cpp
        src/assets/texture/TextureAsset.cpp
        src/assets/material/CpuMaterialAsset.cpp
    )
    target_link_libraries(
        SenTwinModelArtifactTests
        PRIVATE
            nlohmann_json::nlohmann_json
            glm::glm
            SenTwinAssimpImporter
            Threads::Threads)
    add_test(NAME SenTwinModelArtifactTests COMMAND SenTwinModelArtifactTests)
    add_test(NAME SenTwinModelPrefabImportTests COMMAND SenTwinModelArtifactTests --model-prefab-import)
    add_test(NAME SenTwinModelSkinImportTests COMMAND SenTwinModelArtifactTests --model-skin-import)
    add_test(NAME SenTwinModelAnimationImportTests COMMAND SenTwinModelArtifactTests --model-animation-import)

    add_executable(SenTwinAssetLoadJobTests
        tests/assets/AssetLoadJobTests.cpp
        src/assets/MaterialAssetSerializer.cpp
        src/assets/AssetLoadJob.cpp
        src/assets/CpuAssetCache.cpp
        src/assets/artifact/ArtifactHeader.cpp
        src/assets/artifact/ModelArtifact.cpp
        src/assets/environment/EnvironmentAsset.cpp
        src/assets/artifact/ModelContainerArtifact.cpp
        src/assets/registry/AssetRegistryEntry.cpp
        src/assets/core/AssetBounds.cpp
        src/assets/model/MeshVertexStreams.cpp
        src/assets/model/ModelMeshAsset.cpp
        src/assets/model/ModelAsset.cpp
        src/assets/texture/TextureAsset.cpp
        src/assets/material/CpuMaterialAsset.cpp
    )
    target_link_libraries(
        SenTwinAssetLoadJobTests
        PRIVATE nlohmann_json::nlohmann_json glm::glm Threads::Threads)
    target_compile_definitions(SenTwinAssetLoadJobTests PRIVATE SENTWIN_CPU_CACHE_TEST_HOOKS)
    add_test(NAME SenTwinAssetLoadJobTests COMMAND SenTwinAssetLoadJobTests)

    add_executable(SenTwinStagingBufferPoolTests
        tests/rhi/StagingBufferPoolTests.cpp
        src/rhi/vulkan/StagingBufferPool.cpp
        src/VulkanBufferUtils.cpp
    )
    target_link_libraries(
        SenTwinStagingBufferPoolTests PRIVATE Vulkan::Vulkan glfw)
    add_test(
        NAME SenTwinStagingBufferPoolTests
        COMMAND SenTwinStagingBufferPoolTests)

    add_executable(SenTwinGpuUploadQueueShutdownTests
        tests/rhi/GpuUploadQueueShutdownTests.cpp
        src/rhi/vulkan/GpuUploadQueue.cpp
        src/rhi/vulkan/StagingBufferPool.cpp
        src/VulkanBufferUtils.cpp
        src/core/Log.cpp
    )
    target_link_libraries(
        SenTwinGpuUploadQueueShutdownTests
        PRIVATE Vulkan::Vulkan glfw spdlog::spdlog)
    add_test(
        NAME SenTwinGpuUploadQueueShutdownTests
        COMMAND SenTwinGpuUploadQueueShutdownTests)

    add_executable(SenTwinGpuPageAllocatorTests
        tests/rhi/GpuPageAllocatorTests.cpp
        src/rhi/vulkan/GpuPageAllocator.cpp
    )
    target_link_libraries(
        SenTwinGpuPageAllocatorTests PRIVATE Vulkan::Vulkan glfw)
    add_test(
        NAME SenTwinGpuPageAllocatorTests
        COMMAND SenTwinGpuPageAllocatorTests)

    add_executable(SenTwinChunkResidencyManagerTests
        tests/rhi/ChunkResidencyManagerTests.cpp
        src/rhi/vulkan/ChunkResidencyManager.cpp
    )
    target_link_libraries(
        SenTwinChunkResidencyManagerTests PRIVATE Vulkan::Vulkan glfw)
    add_test(
        NAME SenTwinChunkResidencyManagerTests
        COMMAND SenTwinChunkResidencyManagerTests)

    add_executable(SenTwinChunkGpuUploadSchedulerTests
        tests/rhi/ChunkGpuUploadSchedulerTests.cpp
        src/assets/core/AssetBounds.cpp
        src/rhi/vulkan/ChunkResidencyManager.cpp
        src/rhi/vulkan/ChunkGpuUploadScheduler.cpp
        src/rhi/vulkan/GpuPageAllocator.cpp
        src/rhi/vulkan/VulkanBufferPagePool.cpp
        src/rhi/vulkan/GpuUploadQueue.cpp
        src/rhi/vulkan/StagingBufferPool.cpp
        src/VulkanBufferUtils.cpp
        src/core/Log.cpp
    )
    target_link_libraries(
        SenTwinChunkGpuUploadSchedulerTests
        PRIVATE Vulkan::Vulkan glfw glm::glm spdlog::spdlog)
    add_test(
        NAME SenTwinChunkGpuUploadSchedulerTests
        COMMAND SenTwinChunkGpuUploadSchedulerTests)

    add_executable(SenTwinGpuMeshResidencyTests
        tests/rhi/GpuMeshResidencyTests.cpp
        src/assets/core/AssetBounds.cpp
        src/assets/model/MeshVertexStreams.cpp
        src/assets/model/ModelMeshAsset.cpp
        src/rhi/vulkan/GpuBuffer.cpp
        src/rhi/vulkan/GpuMesh.cpp
        src/rhi/vulkan/GpuPageAllocator.cpp
        src/rhi/vulkan/VulkanBufferPagePool.cpp
        src/rhi/vulkan/GpuUploadQueue.cpp
        src/rhi/vulkan/StagingBufferPool.cpp
        src/VulkanBufferUtils.cpp
        src/core/Log.cpp
    )
    target_link_libraries(
        SenTwinGpuMeshResidencyTests
        PRIVATE Vulkan::Vulkan glfw glm::glm spdlog::spdlog)
    add_test(
        NAME SenTwinGpuMeshResidencyTests
        COMMAND SenTwinGpuMeshResidencyTests)

    add_executable(SenTwinMeshletVisibilityTests
        tests/rhi/MeshletVisibilityTests.cpp
        src/assets/core/AssetBounds.cpp
        src/scene/Frustum.cpp
        src/rhi/vulkan/MeshletVisibility.cpp
    )
    target_link_libraries(
        SenTwinMeshletVisibilityTests
        PRIVATE Vulkan::Vulkan glm::glm)
    add_test(
        NAME SenTwinMeshletVisibilityTests
        COMMAND SenTwinMeshletVisibilityTests)

    add_executable(SenTwinViewRenderPolicyTests
        tests/rhi/ViewRenderPolicyTests.cpp)
    add_test(
        NAME SenTwinViewRenderPolicyTests
        COMMAND SenTwinViewRenderPolicyTests)

    add_executable(SenTwinHiZOcclusionControllerTests
        tests/rhi/HiZOcclusionControllerTests.cpp
        src/rhi/vulkan/HiZOcclusionController.cpp
    )
    target_link_libraries(
        SenTwinHiZOcclusionControllerTests
        PRIVATE glm::glm)
    add_test(
        NAME SenTwinHiZOcclusionControllerTests
        COMMAND SenTwinHiZOcclusionControllerTests)

    add_executable(SenTwinResourceWorkAdmissionTests tests/core/ResourceWorkAdmissionTests.cpp)
    add_executable(SenTwinResourceCommitBudgetTests tests/core/ResourceCommitBudgetTests.cpp)
    add_test(NAME SenTwinResourceCommitBudgetTests COMMAND SenTwinResourceCommitBudgetTests)
    set_tests_properties(SenTwinResourceCommitBudgetTests PROPERTIES TIMEOUT 30)
    target_link_libraries(SenTwinResourceWorkAdmissionTests PRIVATE Threads::Threads)
    add_test(NAME SenTwinResourceWorkAdmissionTests COMMAND SenTwinResourceWorkAdmissionTests)
    set_tests_properties(SenTwinResourceWorkAdmissionTests PROPERTIES TIMEOUT 30)

    add_executable(SenTwinTextureResidencyManagerTests
        tests/rhi/TextureResidencyManagerTests.cpp
        src/rhi/vulkan/TextureResidencyManager.cpp
        src/assets/texture/DefaultTextureAssets.cpp
        src/assets/artifact/ArtifactHeader.cpp
        src/assets/artifact/ModelArtifact.cpp
        src/assets/environment/EnvironmentAsset.cpp
        src/assets/registry/AssetRegistryEntry.cpp
        src/assets/core/AssetBounds.cpp
        src/assets/model/MeshVertexStreams.cpp
        src/assets/model/ModelMeshAsset.cpp
        src/assets/model/ModelAsset.cpp
        src/assets/texture/TextureAsset.cpp
        src/assets/material/CpuMaterialAsset.cpp
    )
    target_link_libraries(
        SenTwinTextureResidencyManagerTests
        PRIVATE nlohmann_json::nlohmann_json glm::glm Threads::Threads)
    add_test(
        NAME SenTwinTextureResidencyManagerTests
        COMMAND SenTwinTextureResidencyManagerTests)
    set_tests_properties(SenTwinTextureResidencyManagerTests PROPERTIES TIMEOUT 30)

    add_executable(SenTwinVulkanBufferPagePoolTests
        tests/rhi/VulkanBufferPagePoolTests.cpp
        src/assets/core/AssetBounds.cpp
        src/rhi/vulkan/GpuPageAllocator.cpp
        src/rhi/vulkan/VulkanBufferPagePool.cpp
    )
    target_link_libraries(
        SenTwinVulkanBufferPagePoolTests PRIVATE Vulkan::Vulkan glfw)
    add_test(
        NAME SenTwinVulkanBufferPagePoolTests
        COMMAND SenTwinVulkanBufferPagePoolTests)

    add_executable(SenTwinProjectPanelStateTests
        tests/editor/ProjectPanelStateTests.cpp
        src/scene/GameObjectId.cpp
        src/editor/EditorSelection.cpp)
    target_include_directories(SenTwinProjectPanelStateTests PRIVATE src)
    add_test(NAME SenTwinProjectPanelStateTests COMMAND SenTwinProjectPanelStateTests)

    add_executable(SenTwinAssetGridLayoutTests
        tests/editor/AssetGridLayoutTests.cpp
        src/editor/EditorTheme.cpp
        src/editor/ProjectDirectoryCache.cpp)
    target_include_directories(SenTwinAssetGridLayoutTests PRIVATE src)
    target_link_libraries(SenTwinAssetGridLayoutTests PRIVATE imgui::imgui Threads::Threads)
    add_test(NAME SenTwinAssetGridLayoutTests COMMAND SenTwinAssetGridLayoutTests)

    add_executable(SenTwinProjectDirectoryCacheTests
        tests/editor/ProjectDirectoryCacheTests.cpp
        src/editor/ProjectDirectoryCache.cpp
    )
    target_link_libraries(
        SenTwinProjectDirectoryCacheTests PRIVATE Threads::Threads)
    add_test(
        NAME SenTwinProjectDirectoryCacheTests
        COMMAND SenTwinProjectDirectoryCacheTests)

    add_executable(SenTwinProjectDirectoryDisplayListTests
        tests/editor/ProjectDirectoryDisplayListTests.cpp
        src/editor/ProjectDirectoryCache.cpp)
    target_include_directories(SenTwinProjectDirectoryDisplayListTests PRIVATE src)
    target_link_libraries(SenTwinProjectDirectoryDisplayListTests PRIVATE Threads::Threads)
    add_test(NAME SenTwinProjectDirectoryDisplayListTests COMMAND SenTwinProjectDirectoryDisplayListTests)

    add_executable(SenTwinProjectAssetEventQueueTests
        tests/editor/ProjectAssetEventQueueTests.cpp
        src/editor/ProjectAssetEventQueue.cpp
    )
    add_test(
        NAME SenTwinProjectAssetEventQueueTests
        COMMAND SenTwinProjectAssetEventQueueTests)

    add_executable(SenTwinScriptCreationModelTests tests/editor/ScriptCreationModelTests.cpp)
    target_include_directories(SenTwinScriptCreationModelTests PRIVATE src)
    add_test(NAME SenTwinScriptCreationModelTests COMMAND SenTwinScriptCreationModelTests)
    add_executable(SenTwinScriptSourceMonitorTests tests/editor/ScriptSourceMonitorTests.cpp src/editor/ScriptSourceState.cpp)
    target_include_directories(SenTwinScriptSourceMonitorTests PRIVATE src)
    target_link_libraries(SenTwinScriptSourceMonitorTests PRIVATE nlohmann_json::nlohmann_json Threads::Threads)
    add_test(NAME SenTwinScriptSourceMonitorTests COMMAND SenTwinScriptSourceMonitorTests)

    add_executable(SenTwinScriptCompilationServiceTests
        tests/editor/ScriptCompilationServiceTests.cpp
        src/editor/ScriptCompileJob.cpp
        src/editor/ScriptSourceState.cpp
        src/editor/ScriptCompilationService.cpp
        src/editor/EditorTaskViewModel.cpp
        src/assets/registry/AssetRegistry.cpp
        src/assets/registry/AssetRegistryEntry.cpp
        src/core/Log.cpp)
    target_include_directories(SenTwinScriptCompilationServiceTests PRIVATE src)
    target_link_libraries(SenTwinScriptCompilationServiceTests PRIVATE
        nlohmann_json::nlohmann_json spdlog::spdlog Threads::Threads)
    add_test(NAME SenTwinScriptCompilationServiceTests
        COMMAND SenTwinScriptCompilationServiceTests)

    add_executable(SenTwinScriptCompileJobIntegrationTests
        tests/editor/ScriptCompileJobIntegrationTests.cpp
        src/editor/ScriptCompileJob.cpp
        src/editor/ScriptSourceState.cpp)
    target_include_directories(SenTwinScriptCompileJobIntegrationTests PRIVATE src)
    target_link_libraries(SenTwinScriptCompileJobIntegrationTests PRIVATE
        nlohmann_json::nlohmann_json Threads::Threads)
    target_compile_definitions(SenTwinScriptCompileJobIntegrationTests PRIVATE
        SENTWIN_TEST_SCRIPT_CORE="${CMAKE_SOURCE_DIR}/managed/SenTwin.ScriptCore/bin/$<CONFIG>/net10.0/SenTwin.ScriptCore.dll"
        SENTWIN_TEST_SCRIPT_COMPILER="${CMAKE_SOURCE_DIR}/tools/SenTwin.ScriptCompiler/bin/$<CONFIG>/net10.0/SenTwin.ScriptCompiler.exe")
    add_test(NAME SenTwinScriptCompileJobIntegrationTests
        COMMAND SenTwinScriptCompileJobIntegrationTests)
    set_tests_properties(SenTwinScriptCompileJobIntegrationTests PROPERTIES
        FIXTURES_REQUIRED SenTwinManagedRuntime)

    add_executable(SenTwinModelDeleteLifecycleTests
        tests/editor/ModelDeleteLifecycleTests.cpp
        src/editor/ModelDeleteJob.cpp
        src/editor/ProjectDirectoryCache.cpp
        src/PrimitiveMeshFactory.cpp
        ${SENTWIN_CORE_SOURCES}
        ${SENTWIN_ASSET_SOURCES}
        ${SENTWIN_SCENE_SOURCES}
        src/rhi/vulkan/GpuBuffer.cpp
        src/rhi/vulkan/GpuMesh.cpp
        src/rhi/vulkan/GpuPageAllocator.cpp
        src/rhi/vulkan/GpuUploadQueue.cpp
        src/rhi/vulkan/StagingBufferPool.cpp
        src/rhi/vulkan/VulkanBufferPagePool.cpp
        src/VulkanBufferUtils.cpp
        src/VulkanMesh.cpp
    )
    target_include_directories(
        SenTwinModelDeleteLifecycleTests PRIVATE ${STB_INCLUDE_DIR})
    target_link_libraries(
        SenTwinModelDeleteLifecycleTests
        PRIVATE
            Vulkan::Vulkan
            glfw
            glm::glm
            spdlog::spdlog
            nlohmann_json::nlohmann_json
            SenTwinAssimpImporter
            Threads::Threads)
    add_test(
        NAME SenTwinModelDeleteLifecycleTests
        COMMAND SenTwinModelDeleteLifecycleTests)

    add_executable(SenTwinComponentPropertyRegistryTests
        tests/scene/ComponentPropertyRegistryTests.cpp
        src/editor/EditorCommandStack.cpp
        src/editor/EditorTransaction.cpp
        src/editor/ComponentPropertyCommand.cpp
        src/editor/ScriptInspectorModel.cpp
        src/editor/SetMaterialReferenceCommand.cpp
        src/editor/SetMeshReferenceCommand.cpp
        src/editor/SetModelReferenceCommand.cpp
        src/PrimitiveMeshFactory.cpp
        ${SENTWIN_CORE_SOURCES}
        ${SENTWIN_ASSET_SOURCES}
        ${SENTWIN_SCENE_SOURCES}
        src/rhi/vulkan/GpuBuffer.cpp
        src/rhi/vulkan/GpuMesh.cpp
        src/rhi/vulkan/GpuPageAllocator.cpp
        src/rhi/vulkan/GpuUploadQueue.cpp
        src/rhi/vulkan/StagingBufferPool.cpp
        src/rhi/vulkan/VulkanBufferPagePool.cpp
        src/VulkanBufferUtils.cpp
        src/VulkanMesh.cpp)
    target_include_directories(
        SenTwinComponentPropertyRegistryTests PRIVATE ${STB_INCLUDE_DIR})
    target_link_libraries(
        SenTwinComponentPropertyRegistryTests PRIVATE
        Vulkan::Vulkan glfw glm::glm spdlog::spdlog
        nlohmann_json::nlohmann_json SenTwinAssimpImporter Threads::Threads)
    add_test(NAME SenTwinComponentPropertyRegistryTests
        COMMAND SenTwinComponentPropertyRegistryTests)

    add_executable(SenTwinComponentDescriptorRegistryTests
        tests/editor/ComponentDescriptorRegistryTests.cpp
        src/editor/ComponentDescriptorRegistry.cpp)
    add_test(NAME SenTwinComponentDescriptorRegistryTests
        COMMAND SenTwinComponentDescriptorRegistryTests)

    add_executable(SenTwinAssetPreviewRegistryTests
        tests/editor/AssetPreviewRegistryTests.cpp
        src/editor/preview/AssetPreviewRegistry.cpp)
    target_include_directories(SenTwinAssetPreviewRegistryTests PRIVATE src)
    add_test(NAME SenTwinAssetPreviewRegistryTests
        COMMAND SenTwinAssetPreviewRegistryTests)

    add_executable(SenTwinAssetPreviewServiceTests
        tests/editor/AssetPreviewServiceTests.cpp
        src/editor/preview/AssetPreviewRegistry.cpp
        src/editor/preview/AssetPreviewService.cpp
        src/editor/EditorTaskViewModel.cpp)
    target_include_directories(SenTwinAssetPreviewServiceTests PRIVATE src)
    add_test(NAME SenTwinAssetPreviewServiceTests
        COMMAND SenTwinAssetPreviewServiceTests)

    add_executable(SenTwinAssetPreviewApplicationSessionTests
        tests/editor/AssetPreviewApplicationSessionTests.cpp
        src/editor/preview/AssetPreviewApplicationSession.cpp
        src/editor/preview/AssetPreviewService.cpp
        src/editor/preview/AssetPreviewRegistry.cpp
        src/editor/EditorTaskViewModel.cpp)
    target_include_directories(SenTwinAssetPreviewApplicationSessionTests PRIVATE src)
    add_test(NAME SenTwinAssetPreviewApplicationSessionTests
        COMMAND SenTwinAssetPreviewApplicationSessionTests)

    add_executable(SenTwinTexturePreviewValidationTests
        tests/rhi/TexturePreviewValidationTests.cpp
        src/editor/preview/TexturePreviewGpuBridge.cpp
        src/editor/preview/AssetPreviewService.cpp
        src/editor/preview/AssetPreviewRegistry.cpp
        src/editor/EditorTaskViewModel.cpp
        src/rhi/vulkan/GpuTexture.cpp
        src/rhi/vulkan/GpuUploadQueue.cpp
        src/rhi/vulkan/StagingBufferPool.cpp
        src/VulkanBufferUtils.cpp
        src/assets/texture/TextureAsset.cpp
        src/core/Log.cpp)
    target_include_directories(SenTwinTexturePreviewValidationTests PRIVATE src)
    target_link_libraries(SenTwinTexturePreviewValidationTests PRIVATE Vulkan::Vulkan glfw spdlog::spdlog Threads::Threads)
    add_test(NAME SenTwinTexturePreviewValidationTests COMMAND SenTwinTexturePreviewValidationTests)
    set_tests_properties(SenTwinTexturePreviewValidationTests PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 20)
    add_executable(SenTwinTexturePreviewGpuBridgeTests
        tests/editor/TexturePreviewGpuBridgeTests.cpp
        src/editor/preview/TexturePreviewGpuBridge.cpp
        src/editor/preview/AssetPreviewService.cpp
        src/editor/preview/AssetPreviewRegistry.cpp
        src/editor/EditorTaskViewModel.cpp)
    target_include_directories(SenTwinTexturePreviewGpuBridgeTests PRIVATE src)
    target_link_libraries(SenTwinTexturePreviewGpuBridgeTests PRIVATE Threads::Threads)
    add_test(NAME SenTwinTexturePreviewGpuBridgeTests COMMAND SenTwinTexturePreviewGpuBridgeTests)
    add_executable(SenTwinTexturePreviewProviderTests
        tests/editor/TexturePreviewProviderTests.cpp
        src/editor/preview/AssetPreviewRegistry.cpp
        src/editor/preview/AssetPreviewService.cpp
        src/editor/EditorTaskViewModel.cpp
        src/editor/preview/TexturePreviewProvider.cpp
        src/assets/texture/TextureAsset.cpp)
    target_include_directories(SenTwinTexturePreviewProviderTests PRIVATE src ${STB_INCLUDE_DIR})
    target_link_libraries(SenTwinTexturePreviewProviderTests PRIVATE Threads::Threads)
    add_test(NAME SenTwinTexturePreviewProviderTests COMMAND SenTwinTexturePreviewProviderTests)
    add_executable(SenTwinMaterialPreviewProviderTests
        tests/editor/MaterialPreviewProviderTests.cpp
        src/assets/core/AssetBounds.cpp
        src/editor/preview/ModelPreviewProvider.cpp
        src/editor/preview/AssetPreviewRegistry.cpp
        src/editor/preview/MaterialPreviewProvider.cpp
        src/assets/material/CpuMaterialAsset.cpp
        src/assets/texture/TextureAsset.cpp)
    target_include_directories(SenTwinMaterialPreviewProviderTests PRIVATE src)
    target_link_libraries(SenTwinMaterialPreviewProviderTests PRIVATE glm::glm)
    add_test(NAME SenTwinMaterialPreviewProviderTests
        COMMAND SenTwinMaterialPreviewProviderTests)

    add_executable(SenTwinModelPreviewProviderTests
        tests/editor/ModelPreviewProviderTests.cpp
        src/editor/preview/AssetPreviewRegistry.cpp
        src/editor/preview/ModelPreviewProvider.cpp
        src/assets/core/AssetBounds.cpp)
    target_include_directories(SenTwinModelPreviewProviderTests PRIVATE src)
    target_link_libraries(SenTwinModelPreviewProviderTests PRIVATE glm::glm)
    add_test(NAME SenTwinModelPreviewProviderTests
        COMMAND SenTwinModelPreviewProviderTests)

    add_executable(SenTwinInspectorComponentMenuTests
        tests/editor/InspectorComponentMenuTests.cpp
        src/editor/InspectorComponentMenu.cpp
        src/editor/ComponentDescriptorRegistry.cpp)
    add_test(NAME SenTwinInspectorComponentMenuTests
        COMMAND SenTwinInspectorComponentMenuTests)

    add_executable(SenTwinComponentSnapshotTests
        tests/scene/ComponentSnapshotTests.cpp
        src/scene/GameObjectId.cpp
        src/scene/ComponentSnapshot.cpp
        src/scene/BehaviorComponent.cpp
        src/scene/ScriptComponent.cpp
        src/scene/CameraComponent.cpp
        src/scene/DirectionalLightComponent.cpp
        src/scene/MeshRendererComponent.cpp
        src/scene/ModelComponent.cpp
        src/scene/TransformComponent.cpp
        src/scene/Transform.cpp)
    target_link_libraries(SenTwinComponentSnapshotTests PRIVATE glm::glm)
    add_test(NAME SenTwinComponentSnapshotTests COMMAND SenTwinComponentSnapshotTests)

    add_executable(SenTwinSceneComponentMutationTests
        tests/scene/SceneComponentMutationTests.cpp
        src/runtime/ui/UIRuntimeLayoutSystem.cpp
        src/runtime/ui/UIDrawCommand.cpp
        src/runtime/ui/RuntimeFont.cpp
        src/runtime/ui/UITextLayout.cpp
        src/PrimitiveMeshFactory.cpp
        ${SENTWIN_CORE_SOURCES}
        ${SENTWIN_ASSET_SOURCES}
        ${SENTWIN_SCENE_SOURCES}
        src/rhi/vulkan/GpuBuffer.cpp
        src/rhi/vulkan/GpuMesh.cpp
        src/rhi/vulkan/GpuPageAllocator.cpp
        src/rhi/vulkan/GpuUploadQueue.cpp
        src/rhi/vulkan/StagingBufferPool.cpp
        src/rhi/vulkan/VulkanBufferPagePool.cpp
        src/VulkanBufferUtils.cpp
        src/VulkanMesh.cpp)
    target_include_directories(
        SenTwinSceneComponentMutationTests PRIVATE src ${STB_INCLUDE_DIR})
    target_compile_definitions(SenTwinSceneComponentMutationTests PRIVATE
        SENTWIN_TEST_FONT_ROOT="${CMAKE_SOURCE_DIR}/assets/editor/fonts")
    target_link_libraries(
        SenTwinSceneComponentMutationTests PRIVATE
        Vulkan::Vulkan glfw glm::glm spdlog::spdlog
        nlohmann_json::nlohmann_json SenTwinAssimpImporter Threads::Threads)
    add_test(NAME SenTwinSceneComponentMutationTests
        COMMAND SenTwinSceneComponentMutationTests)

    add_executable(SenTwinBuiltinPrimitiveTests
        tests/scene/BuiltinPrimitiveTests.cpp
        src/PrimitiveMeshFactory.cpp
        ${SENTWIN_CORE_SOURCES}
        ${SENTWIN_ASSET_SOURCES}
        ${SENTWIN_SCENE_SOURCES}
        src/rhi/vulkan/GpuBuffer.cpp
        src/rhi/vulkan/GpuMesh.cpp
        src/rhi/vulkan/GpuPageAllocator.cpp
        src/rhi/vulkan/GpuUploadQueue.cpp
        src/rhi/vulkan/StagingBufferPool.cpp
        src/rhi/vulkan/VulkanBufferPagePool.cpp
        src/VulkanBufferUtils.cpp
        src/VulkanMesh.cpp)
    target_include_directories(
        SenTwinBuiltinPrimitiveTests PRIVATE ${STB_INCLUDE_DIR})
    target_link_libraries(SenTwinBuiltinPrimitiveTests PRIVATE
        Vulkan::Vulkan glfw glm::glm spdlog::spdlog
        nlohmann_json::nlohmann_json SenTwinAssimpImporter Threads::Threads)
    add_test(NAME SenTwinBuiltinPrimitiveTests COMMAND SenTwinBuiltinPrimitiveTests)

    add_executable(SenTwinSceneAuthoringSnapshotTests
        tests/scene/SceneAuthoringSnapshotTests.cpp
        src/PrimitiveMeshFactory.cpp
        ${SENTWIN_CORE_SOURCES}
        ${SENTWIN_ASSET_SOURCES}
        ${SENTWIN_SCENE_SOURCES}
        src/editor/PlayModeIdentity.cpp
        src/rhi/vulkan/GpuBuffer.cpp
        src/rhi/vulkan/GpuMesh.cpp
        src/rhi/vulkan/GpuPageAllocator.cpp
        src/rhi/vulkan/GpuUploadQueue.cpp
        src/rhi/vulkan/StagingBufferPool.cpp
        src/rhi/vulkan/VulkanBufferPagePool.cpp
        src/VulkanBufferUtils.cpp
        src/VulkanMesh.cpp)
    target_include_directories(
        SenTwinSceneAuthoringSnapshotTests PRIVATE src ${STB_INCLUDE_DIR})
    target_link_libraries(
        SenTwinSceneAuthoringSnapshotTests PRIVATE
        Vulkan::Vulkan glfw glm::glm spdlog::spdlog
        nlohmann_json::nlohmann_json SenTwinAssimpImporter Threads::Threads)
    add_test(NAME SenTwinSceneAuthoringSnapshotTests
        COMMAND SenTwinSceneAuthoringSnapshotTests)

    add_executable(SenTwinPrefabDataTests
        src/runtime/ui/UIWorldCanvasGeometry.cpp
        src/runtime/ui/UIWorldPointer.cpp src/runtime/ui/SceneUIInteractionCache.cpp
        tests/runtime/RuntimeCameraQueryTests.cpp
        src/runtime/SceneCameraQuery.cpp src/runtime/CameraQueryBridge.cpp
        src/input/InputActionSnapshot.cpp src/input/InputActionRuntime.cpp
        tests/scene/PrefabDataTests.cpp
        tests/editor/ModelPrefabPlacementTests.cpp
        tests/editor/PrefabApplyPlanTests.cpp
        tests/editor/HierarchyControllerTests.cpp
        tests/editor/HierarchyPanelTests.cpp
        tests/editor/HierarchyUiTests.cpp
        tests/editor/InspectorUiTests.cpp
        tests/editor/InspectorPanelTests.cpp
        tests/editor/CameraLightDrawerTests.cpp
        tests/scene/LocalLightDataTests.cpp
        src/scene/SceneRestoreTransaction.cpp
        src/editor/PlayModeIdentity.cpp
        tests/editor/PhysicsDrawerTests.cpp
        tests/editor/UIComponentDrawerTests.cpp
        tests/editor/UIEditorOverlapMenuTests.cpp
        src/editor/UIEditorOverlapMenu.cpp
        tests/editor/ScriptInspectorDrawerTests.cpp
        tests/editor/AssetInspectorPanelTests.cpp
        src/input/InputDeviceState.cpp
        src/runtime/ui/UIRuntimeLayoutSystem.cpp
        src/runtime/ui/UIDrawCommand.cpp
        src/runtime/ui/UIHitTester.cpp
        src/physics/PhysicsSceneBridge.cpp
        tests/editor/InspectorTransformTests.cpp
        tests/editor/InspectorResourceTests.cpp
        src/editor/SceneRevisionState.cpp
        src/editor/HierarchyController.cpp
        src/editor/HierarchyPanel.cpp
        src/editor/InspectorPanel.cpp
        src/editor/InspectorSelectionEdit.cpp
        src/editor/InspectorPropertyEdit.cpp
        src/editor/InspectorPropertyEditCoordinator.cpp
        src/editor/InspectorEditController.cpp
        src/editor/InspectorResourceController.cpp
        src/editor/ModelComponentDrawer.cpp
        src/editor/MeshRendererComponentDrawer.cpp
        src/editor/SetModelReferenceCommand.cpp
        src/editor/SetMeshReferenceCommand.cpp
        src/editor/SetMaterialReferenceCommand.cpp
        src/editor/TransformComponentDrawer.cpp
        src/editor/TransformCommand.cpp
        src/editor/CameraComponentDrawer.cpp
        src/editor/ColliderComponentDrawer.cpp
        src/editor/UIComponentDrawers.cpp
        src/editor/ScriptComponentDrawer.cpp
        src/editor/AssetInspectorPanel.cpp
        src/editor/MaterialTextureReference.cpp
        src/editor/AssetInspectorActions.cpp
        src/editor/InspectorObjectController.cpp
        src/editor/BehaviorComponentDrawer.cpp
        src/editor/InspectorPrefabSection.cpp
        src/editor/RemoveComponentCommand.cpp
        src/runtime/RuntimeBehaviorRegistry.cpp
        src/editor/preview/AssetPreviewService.cpp
        src/editor/preview/AssetPreviewRegistry.cpp
        src/editor/preview/TexturePreviewProvider.cpp
        src/editor/EditorTaskViewModel.cpp
        src/editor/ScriptInspectorController.cpp
        src/editor/ScriptInspectorModel.cpp
        src/editor/ScriptCompileJob.cpp
        src/editor/ScriptSourceState.cpp
        src/editor/AddComponentCommand.cpp
        src/editor/RigidbodyComponentDrawer.cpp
        src/editor/DirectionalLightComponentDrawer.cpp
        src/editor/LocalLightComponentDrawer.cpp
        src/editor/ComponentPropertyCommand.cpp
        src/editor/EditorPicker.cpp
        src/editor/InspectorComponentMenu.cpp
        src/editor/ComponentDescriptorRegistry.cpp
        src/editor/HierarchyPresentation.cpp
        src/editor/EditorHierarchyFilter.cpp
        src/editor/EditorTheme.cpp
        src/editor/EditorSelection.cpp
        src/editor/EditorCommandStack.cpp
        src/editor/EditorTransaction.cpp
        src/editor/CreateGameObjectCommand.cpp
        src/editor/DeleteGameObjectCommand.cpp
        src/editor/DuplicateGameObjectCommand.cpp
        src/editor/GameObjectPropertyCommands.cpp
        src/editor/ReparentGameObjectCommand.cpp
        src/editor/InstantiatePrefabCommand.cpp
        src/editor/ConvertLegacyModelCommand.cpp
        src/scene/LegacyModelConversion.cpp
        src/editor/PrefabInstanceCommand.cpp
        src/editor/PrefabApplyPlan.cpp
        src/editor/PrefabApplyCommand.cpp
        src/editor/PrefabCreationProjectUpdater.cpp
        src/editor/PrefabSourceLinkService.cpp
        src/editor/ProjectAssetEventQueue.cpp
        src/editor/ProjectDirectoryCache.cpp
        src/PrimitiveMeshFactory.cpp
        ${SENTWIN_CORE_SOURCES}
        ${SENTWIN_ASSET_SOURCES}
        ${SENTWIN_SCENE_SOURCES}
        src/rhi/vulkan/GpuBuffer.cpp
        src/rhi/vulkan/GpuMesh.cpp
        src/rhi/vulkan/GpuPageAllocator.cpp
        src/rhi/vulkan/GpuUploadQueue.cpp
        src/rhi/vulkan/StagingBufferPool.cpp
        src/rhi/vulkan/VulkanBufferPagePool.cpp
        src/VulkanBufferUtils.cpp
        src/VulkanMesh.cpp)
    target_include_directories(SenTwinPrefabDataTests PRIVATE src ${STB_INCLUDE_DIR})
    target_link_libraries(SenTwinPrefabDataTests PRIVATE
        SenTwinCoordinateQueries
        Vulkan::Vulkan glfw glm::glm spdlog::spdlog imgui::imgui
        nlohmann_json::nlohmann_json SenTwinAssimpImporter SenTwinPhysics Threads::Threads)
    if(WIN32)
        target_link_libraries(SenTwinPrefabDataTests PRIVATE opengl32)
    else()
        find_package(OpenGL REQUIRED)
        target_link_libraries(SenTwinPrefabDataTests PRIVATE OpenGL::GL)
    endif()
    target_compile_definitions(SenTwinPrefabDataTests PRIVATE
        HIERARCHY_UI_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}"
        HIERARCHY_UI_OUTPUT_ROOT="${CMAKE_CURRENT_BINARY_DIR}/Testing/HierarchyUi")
    add_test(NAME SenTwinPrefabDataTests COMMAND SenTwinPrefabDataTests)
    set(model_prefab_placement_fixture "${CMAKE_CURRENT_BINARY_DIR}/Testing/resource-acceptance-model-prefab-placement")
    add_test(NAME SenTwinModelPrefabPlacementFixture COMMAND SenTwinModelArtifactTests
        --prepare-model-prefab-placement "${model_prefab_placement_fixture}")
    set_tests_properties(SenTwinModelPrefabPlacementFixture PROPERTIES FIXTURES_SETUP ModelPrefabPlacement)
    if(TARGET SenTwinPlayerBuildServiceTests)
        add_test(NAME SenTwinModelSkinPlayerTests COMMAND powershell -NoProfile
            -ExecutionPolicy Bypass -File "${CMAKE_CURRENT_SOURCE_DIR}/tests/build/RunSkinPlayerTests.ps1"
            -Builder "$<TARGET_FILE:SenTwinPlayerBuildServiceTests>" -PlayerDirectory "$<TARGET_FILE_DIR:SenTwinPlayer>")
        set_tests_properties(SenTwinModelSkinPlayerTests PROPERTIES TIMEOUT 185 SKIP_RETURN_CODE 77)
        add_test(NAME SenTwinModelAnimationPlayerTests COMMAND powershell -NoProfile
            -ExecutionPolicy Bypass -File "${CMAKE_CURRENT_SOURCE_DIR}/tests/build/RunSkinPlayerTests.ps1"
            -Builder "$<TARGET_FILE:SenTwinPlayerBuildServiceTests>" -PlayerDirectory "$<TARGET_FILE_DIR:SenTwinPlayer>" -Animation)
        set_tests_properties(SenTwinModelAnimationPlayerTests PROPERTIES TIMEOUT 185 SKIP_RETURN_CODE 77)
        add_test(NAME SenTwinModelPrefabPlayerPackageTests COMMAND powershell -NoProfile
            -ExecutionPolicy Bypass -File "${CMAKE_CURRENT_SOURCE_DIR}/tests/editor/RunModelPrefabPlayerPackageTests.ps1"
            -Builder "$<TARGET_FILE:SenTwinPlayerBuildServiceTests>" -PlayerDirectory "$<TARGET_FILE_DIR:SenTwinPlayer>"
            -Project "${model_prefab_placement_fixture}/Placement.project")
        set_tests_properties(SenTwinModelPrefabPlayerPackageTests PROPERTIES
            FIXTURES_REQUIRED ModelPrefabPlacement RESOURCE_LOCK ModelPrefabPlacement TIMEOUT 120 SKIP_RETURN_CODE 77)
        add_test(NAME SenTwinModelPrefabVariantPlayerPackageTests COMMAND powershell -NoProfile
            -ExecutionPolicy Bypass -File "${CMAKE_CURRENT_SOURCE_DIR}/tests/editor/RunModelPrefabPlayerPackageTests.ps1"
            -Builder "$<TARGET_FILE:SenTwinPlayerBuildServiceTests>" -PlayerDirectory "$<TARGET_FILE_DIR:SenTwinPlayer>"
            -Project "${model_prefab_placement_fixture}/Placement.project" -Variants)
        set_tests_properties(SenTwinModelPrefabVariantPlayerPackageTests PROPERTIES
            FIXTURES_REQUIRED ModelPrefabPlacement RESOURCE_LOCK ModelPrefabPlacement TIMEOUT 120 SKIP_RETURN_CODE 77)
        add_test(NAME SenTwinNestedModelPrefabPlayerPackageTests COMMAND powershell -NoProfile
            -ExecutionPolicy Bypass -File "${CMAKE_CURRENT_SOURCE_DIR}/tests/editor/RunModelPrefabPlayerPackageTests.ps1"
            -Builder "$<TARGET_FILE:SenTwinPlayerBuildServiceTests>" -PlayerDirectory "$<TARGET_FILE_DIR:SenTwinPlayer>"
            -Project "${model_prefab_placement_fixture}/Placement.project" -Nested)
        set_tests_properties(SenTwinNestedModelPrefabPlayerPackageTests PROPERTIES
            FIXTURES_REQUIRED ModelPrefabPlacement RESOURCE_LOCK ModelPrefabPlacement TIMEOUT 120 SKIP_RETURN_CODE 77)
    endif()
    add_test(NAME SenTwinModelPrefabPlacementTests COMMAND SenTwinPrefabDataTests
        --model-prefab-placement "${model_prefab_placement_fixture}")
    set_tests_properties(SenTwinModelPrefabPlacementTests PROPERTIES FIXTURES_REQUIRED ModelPrefabPlacement)
    add_test(NAME SenTwinModelPrefabOverrideTests COMMAND SenTwinPrefabDataTests
        --model-prefab-overrides "${model_prefab_placement_fixture}")
    set_tests_properties(SenTwinModelPrefabOverrideTests PROPERTIES
        FIXTURES_REQUIRED ModelPrefabPlacement RESOURCE_LOCK ModelPrefabPlacement)
    add_test(NAME SenTwinLegacyModelConversionTests COMMAND SenTwinPrefabDataTests
        --legacy-model-conversion "${model_prefab_placement_fixture}")
    set_tests_properties(SenTwinLegacyModelConversionTests PROPERTIES
        FIXTURES_REQUIRED ModelPrefabPlacement RESOURCE_LOCK ModelPrefabPlacement)
    set(model_prefab_reimport_fixture "${CMAKE_CURRENT_BINARY_DIR}/Testing/model-prefab-reimport")
    add_test(NAME SenTwinModelPrefabReimportFixture COMMAND SenTwinModelArtifactTests
        --prepare-model-prefab-reimport "${model_prefab_reimport_fixture}")
    set_tests_properties(SenTwinModelPrefabReimportFixture PROPERTIES FIXTURES_SETUP ModelPrefabReimport)
    add_test(NAME SenTwinModelPrefabReimportTests COMMAND SenTwinPrefabDataTests
        --model-prefab-reimport "${model_prefab_reimport_fixture}")
    set_tests_properties(SenTwinModelPrefabReimportTests PROPERTIES FIXTURES_REQUIRED ModelPrefabReimport)
    if(WIN32)
        set(model_prefab_variant_fixture "${CMAKE_CURRENT_BINARY_DIR}/Testing/model-prefab-variant")
        add_test(NAME SenTwinModelPrefabVariantFixture COMMAND SenTwinModelArtifactTests
            --prepare-model-prefab-reimport "${model_prefab_variant_fixture}")
        set_tests_properties(SenTwinModelPrefabVariantFixture PROPERTIES FIXTURES_SETUP ModelPrefabVariant)
        add_test(NAME SenTwinModelPrefabVariantTests COMMAND SenTwinPrefabDataTests
            --model-prefab-variant "${model_prefab_variant_fixture}")
        set_tests_properties(SenTwinModelPrefabVariantTests PROPERTIES FIXTURES_REQUIRED ModelPrefabVariant)
        set(model_prefab_nesting_fixture "${CMAKE_CURRENT_BINARY_DIR}/Testing/model-prefab-nesting")
        add_test(NAME SenTwinNestedModelPrefabFixture COMMAND SenTwinModelArtifactTests
            --prepare-model-prefab-reimport "${model_prefab_nesting_fixture}")
        set_tests_properties(SenTwinNestedModelPrefabFixture PROPERTIES FIXTURES_SETUP NestedModelPrefab)
        add_test(NAME SenTwinNestedModelPrefabTests COMMAND SenTwinPrefabDataTests
            --model-prefab-nesting "${model_prefab_nesting_fixture}")
        set_tests_properties(SenTwinNestedModelPrefabTests PROPERTIES FIXTURES_REQUIRED NestedModelPrefab)
        add_test(NAME SenTwinModelPrefabRenderingTests COMMAND powershell -NoProfile
            -ExecutionPolicy Bypass -File "${CMAKE_CURRENT_SOURCE_DIR}/tests/editor/RunModelPrefabRenderingTests.ps1"
            -Editor "$<TARGET_FILE:SenTwinEditor>" -Fixture "${model_prefab_placement_fixture}")
        set_tests_properties(SenTwinModelPrefabRenderingTests PROPERTIES
            FIXTURES_REQUIRED ModelPrefabPlacement RESOURCE_LOCK ModelPrefabPlacement TIMEOUT 120)
        set_tests_properties(SenTwinModelPrefabPlacementTests PROPERTIES RESOURCE_LOCK ModelPrefabPlacement)
    endif()
    add_test(NAME SenTwinPrefabApplyPlanTests COMMAND SenTwinPrefabDataTests --prefab-apply-plan)
    add_test(NAME SenTwinRuntimeCameraQueryTests COMMAND SenTwinPrefabDataTests --runtime-camera-query)
    # Share the existing Scene test runtime instead of recompiling it into a second executable.
    add_test(NAME SenTwinHierarchyControllerTests COMMAND SenTwinPrefabDataTests --hierarchy-controller)
    add_test(NAME SenTwinHierarchyPanelTests COMMAND SenTwinPrefabDataTests --hierarchy-panel)
    add_test(NAME SenTwinInspectorPanelTests COMMAND SenTwinPrefabDataTests --inspector-panel)
    add_test(NAME SenTwinCameraLightDrawerTests COMMAND SenTwinPrefabDataTests --camera-light-drawers)
    add_test(NAME SenTwinLocalLightDataTests COMMAND SenTwinPrefabDataTests --local-lights)
    add_test(NAME SenTwinPhysicsDrawerTests COMMAND SenTwinPrefabDataTests --physics-drawers)
    add_test(NAME SenTwinUIComponentDrawerTests COMMAND SenTwinPrefabDataTests --ui-component-drawers)
    add_test(NAME SenTwinUIEditorOverlapMenuTests COMMAND SenTwinPrefabDataTests --ui-overlap-menu)
    add_test(NAME SenTwinScriptInspectorDrawerTests COMMAND SenTwinPrefabDataTests --script-inspector-drawer)
    add_test(NAME SenTwinAssetInspectorPanelTests COMMAND SenTwinPrefabDataTests --asset-inspector)
    add_test(NAME SenTwinInspectorTransformTests COMMAND SenTwinPrefabDataTests --inspector-transform)
    add_test(NAME SenTwinInspectorResourceTests COMMAND SenTwinPrefabDataTests --inspector-resource)
    add_test(NAME SenTwinHierarchyUiTests COMMAND SenTwinPrefabDataTests --hierarchy-ui)
    add_test(NAME SenTwinInspectorUiTests COMMAND SenTwinPrefabDataTests --inspector-ui)
    add_test(NAME SenTwinInspectorUiEvidenceTests COMMAND SenTwinPrefabDataTests --inspector-ui --self-check-diff)
    set_tests_properties(SenTwinInspectorUiTests SenTwinInspectorUiEvidenceTests PROPERTIES TIMEOUT 180 RUN_SERIAL TRUE)
    add_test(NAME SenTwinHierarchyUiEvidenceTests COMMAND SenTwinPrefabDataTests --hierarchy-ui --self-check-diff)
    set_tests_properties(SenTwinHierarchyUiTests PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120 RUN_SERIAL TRUE)
    set_tests_properties(SenTwinHierarchyUiEvidenceTests PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60 RUN_SERIAL TRUE)

    add_executable(SenTwinCandidateSceneStateTests
        tests/scene/CandidateSceneStateTests.cpp
        src/PrimitiveMeshFactory.cpp
        ${SENTWIN_CORE_SOURCES}
        ${SENTWIN_ASSET_SOURCES}
        ${SENTWIN_SCENE_SOURCES}
        src/editor/PlayModeIdentity.cpp
        src/rhi/vulkan/GpuBuffer.cpp
        src/rhi/vulkan/GpuMesh.cpp
        src/rhi/vulkan/GpuPageAllocator.cpp
        src/rhi/vulkan/GpuUploadQueue.cpp
        src/rhi/vulkan/StagingBufferPool.cpp
        src/rhi/vulkan/VulkanBufferPagePool.cpp
        src/VulkanBufferUtils.cpp
        src/VulkanMesh.cpp)
    target_include_directories(
        SenTwinCandidateSceneStateTests PRIVATE src ${STB_INCLUDE_DIR})
    target_link_libraries(
        SenTwinCandidateSceneStateTests PRIVATE
        Vulkan::Vulkan glfw glm::glm spdlog::spdlog
        nlohmann_json::nlohmann_json SenTwinAssimpImporter Threads::Threads)
    add_test(NAME SenTwinCandidateSceneStateTests
        COMMAND SenTwinCandidateSceneStateTests)

    add_executable(SenTwinSceneRestoreTransactionTests
        tests/scene/SceneRestoreTransactionTests.cpp
        src/editor/SceneRevisionState.cpp
        src/PrimitiveMeshFactory.cpp
        ${SENTWIN_CORE_SOURCES}
        ${SENTWIN_ASSET_SOURCES}
        ${SENTWIN_SCENE_SOURCES}
        src/editor/PlayModeIdentity.cpp
        src/scene/SceneRestoreTransaction.cpp
        src/rhi/vulkan/GpuBuffer.cpp
        src/rhi/vulkan/GpuMesh.cpp
        src/rhi/vulkan/GpuPageAllocator.cpp
        src/rhi/vulkan/GpuUploadQueue.cpp
        src/rhi/vulkan/StagingBufferPool.cpp
        src/rhi/vulkan/VulkanBufferPagePool.cpp
        src/VulkanBufferUtils.cpp
        src/VulkanMesh.cpp)
    target_include_directories(
        SenTwinSceneRestoreTransactionTests PRIVATE src ${STB_INCLUDE_DIR})
    target_link_libraries(
        SenTwinSceneRestoreTransactionTests PRIVATE
        Vulkan::Vulkan glfw glm::glm spdlog::spdlog
        nlohmann_json::nlohmann_json SenTwinAssimpImporter SenTwinPhysics Threads::Threads)
    add_test(NAME SenTwinSceneRestoreTransactionTests
        COMMAND SenTwinSceneRestoreTransactionTests)

    add_executable(SenTwinRuntimeBehaviorTests
        tests/runtime/RuntimeBehaviorTests.cpp
        src/runtime/RuntimeBehavior.cpp
        src/editor/PlayModeIdentity.cpp
        src/scene/ComponentProperty.cpp
        src/scene/GameObjectId.cpp
        src/scene/Transform.cpp)
    target_include_directories(SenTwinRuntimeBehaviorTests PRIVATE src)
    target_link_libraries(SenTwinRuntimeBehaviorTests PRIVATE glm::glm)
    add_test(NAME SenTwinRuntimeBehaviorTests COMMAND SenTwinRuntimeBehaviorTests)

    add_executable(SenTwinScriptRuntimeContractTests
        tests/runtime/ScriptRuntimeContractTests.cpp
        src/runtime/ScriptRuntime.cpp
        src/runtime/RuntimeBehavior.cpp
        src/scene/ScriptComponent.cpp
        src/scene/BehaviorComponent.cpp
        src/scene/ComponentProperty.cpp
        src/scene/GameObjectId.cpp
        src/scene/Transform.cpp
        src/editor/PlayModeIdentity.cpp)
    target_include_directories(SenTwinScriptRuntimeContractTests PRIVATE src)
    target_link_libraries(SenTwinScriptRuntimeContractTests PRIVATE glm::glm)
    add_test(NAME SenTwinScriptRuntimeContractTests
        COMMAND SenTwinScriptRuntimeContractTests)

    add_executable(SenTwinCSharpScriptRuntimeTests
        tests/runtime/CSharpScriptRuntimeTests.cpp
        src/runtime/CSharpScriptRuntime.cpp
        src/runtime/ScriptRuntime.cpp
        src/runtime/RuntimeBehavior.cpp
        src/scene/ScriptComponent.cpp
        src/scene/BehaviorComponent.cpp
        src/scene/ComponentProperty.cpp
        src/scene/GameObjectId.cpp
        src/scene/Transform.cpp
        src/editor/PlayModeIdentity.cpp)
    target_include_directories(SenTwinCSharpScriptRuntimeTests PRIVATE src)
    target_link_libraries(SenTwinCSharpScriptRuntimeTests PRIVATE
        glm::glm nlohmann_json::nlohmann_json)
    add_test(NAME SenTwinCSharpScriptRuntimeTests
        COMMAND SenTwinCSharpScriptRuntimeTests)
    set_tests_properties(SenTwinCSharpScriptRuntimeTests PROPERTIES
        LABELS "Runtime;NoVulkan")

    add_executable(SenTwinDirectionalShadowViewBuilderTests
        tests/scene/DirectionalShadowViewBuilderTests.cpp
        src/scene/DirectionalShadowViewBuilder.cpp
        src/scene/DirectionalLightComponent.cpp
        src/scene/Frustum.cpp
        src/scene/Transform.cpp
        src/scene/GameObjectId.cpp
        src/assets/core/AssetBounds.cpp)
    target_include_directories(SenTwinDirectionalShadowViewBuilderTests PRIVATE src)
    target_link_libraries(SenTwinDirectionalShadowViewBuilderTests PRIVATE glm::glm)
    add_test(NAME SenTwinDirectionalShadowViewBuilderTests
        COMMAND SenTwinDirectionalShadowViewBuilderTests)

    add_executable(SenTwinLocalLightViewBuilderTests
        tests/scene/LocalLightViewBuilderTests.cpp
        src/editor/LocalLightGizmoGeometry.cpp
        src/scene/LocalLightViewBuilder.cpp src/scene/Frustum.cpp
        src/scene/GameObjectId.cpp src/assets/core/AssetBounds.cpp)
    target_include_directories(SenTwinLocalLightViewBuilderTests PRIVATE src)
    target_link_libraries(SenTwinLocalLightViewBuilderTests PRIVATE glm::glm)
    target_compile_definitions(SenTwinLocalLightViewBuilderTests PRIVATE SENTWIN_TEST_CONFIGURATION="$<CONFIG>")
    add_test(NAME SenTwinLocalLightViewBuilderTests COMMAND SenTwinLocalLightViewBuilderTests)
    add_executable(SenTwinPointShadowViewTests tests/scene/PointShadowViewTests.cpp
        src/scene/LocalLightViewBuilder.cpp src/scene/Frustum.cpp src/scene/GameObjectId.cpp src/assets/core/AssetBounds.cpp)
    target_include_directories(SenTwinPointShadowViewTests PRIVATE src)
    target_link_libraries(SenTwinPointShadowViewTests PRIVATE glm::glm)
    add_test(NAME SenTwinPointShadowViewTests COMMAND SenTwinPointShadowViewTests)

    configure_file(tests/fixtures/point-light-plane.obj.in
        "${CMAKE_CURRENT_BINARY_DIR}/tests/point-light-plane.obj" COPYONLY)
    add_executable(SenTwinPointLightValidationTests
        src/rhi/vulkan/VulkanSpotShadowDepthPass.cpp
        src/rhi/vulkan/VulkanLocalShadowResources.cpp src/rhi/vulkan/VulkanDirectionalShadowSystem.cpp
        src/rhi/vulkan/VulkanDirectionalShadowDepthPass.cpp
        src/VulkanOffscreenRenderTarget.cpp
        src/assets/environment/EnvironmentAsset.cpp
        src/rhi/vulkan/VulkanViewDisplaySystem.cpp
        tests/rhi/PointLightValidationTests.cpp
        src/rhi/vulkan/GpuTexture.cpp src/rhi/vulkan/GpuUploadQueue.cpp
        src/rhi/vulkan/StagingBufferPool.cpp src/assets/texture/DefaultTextureAssets.cpp src/core/Log.cpp
        src/rhi/vulkan/VulkanLocalLightSystem.cpp
        src/scene/LocalLightViewBuilder.cpp src/scene/Frustum.cpp
        src/scene/GameObjectId.cpp src/VulkanBufferUtils.cpp
        src/assets/core/AssetBounds.cpp src/assets/model/MeshVertexStreams.cpp
        src/assets/model/ModelMeshAsset.cpp src/assets/model/ModelAsset.cpp
        src/assets/texture/TextureAsset.cpp src/assets/material/CpuMaterialAsset.cpp
        src/assets/import/ImportTypes.cpp)
    target_include_directories(SenTwinPointLightValidationTests PRIVATE src)
    target_link_libraries(SenTwinPointLightValidationTests PRIVATE SenTwinAssimpImporter Vulkan::Vulkan glfw glm::glm spdlog::spdlog)
    if(TARGET SenTwinPlayerSceneServices)
        set(_point_shadow_probe "${CMAKE_CURRENT_BINARY_DIR}/Testing/Shaders/point_shadow_probe.frag.spv")
        add_custom_command(OUTPUT "${_point_shadow_probe}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/Testing/Shaders"
            COMMAND "${GLSLANG_VALIDATOR}" -V "${CMAKE_SOURCE_DIR}/tests/rhi/shaders/point_shadow_probe.frag" -o "${_point_shadow_probe}"
            DEPENDS tests/rhi/shaders/point_shadow_probe.frag VERBATIM)
        add_custom_target(SenTwinPointShadowTestShader DEPENDS "${_point_shadow_probe}")
        add_executable(SenTwinEnvironmentSessionValidationTests tests/rhi/EnvironmentSessionValidationTests.cpp
            src/rhi/vulkan/VulkanSpotShadowDepthPass.cpp src/rhi/vulkan/VulkanSpotShadowSystem.cpp
            src/rhi/vulkan/VulkanPointShadowSystem.cpp
            src/rhi/vulkan/SpotShadowGeometry.cpp src/rhi/vulkan/VulkanLocalShadowResources.cpp
            src/rhi/vulkan/VulkanDirectionalShadowSystem.cpp src/rhi/vulkan/VulkanDirectionalShadowDepthPass.cpp
            src/rhi/vulkan/VulkanEnvironmentSystem.cpp src/rhi/vulkan/VulkanTextureSystem.cpp
            src/rhi/vulkan/TextureResidencyManager.cpp src/rhi/vulkan/GpuTexture.cpp
            src/rhi/vulkan/VulkanLocalLightSystem.cpp src/rhi/vulkan/VulkanViewDisplaySystem.cpp
            src/rhi/vulkan/VulkanSelectionOutline.cpp src/VulkanOffscreenRenderTarget.cpp)
        target_link_libraries(SenTwinEnvironmentSessionValidationTests PRIVATE SenTwinPlayerSceneServices SenTwinAssimpImporter)
        target_compile_definitions(SenTwinEnvironmentSessionValidationTests PRIVATE SENTWIN_TEST_CONFIGURATION="$<CONFIG>"
            SENTWIN_POINT_DEPTH_PROBE_SHADER="${_point_shadow_probe}"
            POINT_SHADER_DIR="${SHADER_BINARY_DIR}" POINT_MODEL_FIXTURE="${CMAKE_CURRENT_BINARY_DIR}/tests/point-light-plane.obj")
        add_dependencies(SenTwinEnvironmentSessionValidationTests CompileShaders SenTwinPointShadowTestShader)
        add_test(NAME SenTwinEnvironmentSessionValidationTests COMMAND SenTwinEnvironmentSessionValidationTests)
        set_tests_properties(SenTwinEnvironmentSessionValidationTests PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
        add_test(NAME SenTwinSelectionOutlineValidationTests COMMAND SenTwinEnvironmentSessionValidationTests --selection-outline)
        set_tests_properties(SenTwinSelectionOutlineValidationTests PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60
            ENVIRONMENT_MODIFICATION "SENTWIN_SELECTION_VIEW=unset:")
        add_test(NAME SenTwinPointShadowGenerationValidationTests COMMAND SenTwinEnvironmentSessionValidationTests --point-shadows)
        set_tests_properties(SenTwinPointShadowGenerationValidationTests PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
        add_test(NAME SenTwinPointShadowLightingValidationTests COMMAND SenTwinEnvironmentSessionValidationTests --point-lighting)
        add_test(NAME SenTwinShadowCandidateReuseValidationTests COMMAND SenTwinEnvironmentSessionValidationTests --shadow-reuse)
        set_tests_properties(SenTwinShadowCandidateReuseValidationTests PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
        set_tests_properties(SenTwinPointShadowLightingValidationTests PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
        add_test(NAME SenTwinPointShadowFallbackValidationTests COMMAND SenTwinEnvironmentSessionValidationTests --point-fallback)
        set_tests_properties(SenTwinPointShadowFallbackValidationTests PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
        add_test(NAME SenTwinDirectionalShadowMaskValidationTests COMMAND SenTwinEnvironmentSessionValidationTests --directional-mask)
        add_test(NAME SenTwinDirectionalShadowMaskFallbackValidationTests COMMAND SenTwinEnvironmentSessionValidationTests --directional-mask-fallback)
        set_tests_properties(SenTwinDirectionalShadowMaskValidationTests SenTwinDirectionalShadowMaskFallbackValidationTests PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
    endif()
    target_compile_definitions(SenTwinPointLightValidationTests PRIVATE
        SENTWIN_TEST_CONFIGURATION="$<CONFIG>"
        POINT_SHADER_DIR="${SHADER_BINARY_DIR}"
        POINT_MODEL_FIXTURE="${CMAKE_CURRENT_BINARY_DIR}/tests/point-light-plane.obj")
    add_dependencies(SenTwinPointLightValidationTests CompileShaders)
    add_test(NAME SenTwinPointLightValidationTests COMMAND SenTwinPointLightValidationTests)
    add_test(NAME SenTwinLocalShadowAcceptanceTests COMMAND SenTwinEnvironmentSessionValidationTests --local-shadows)
    set_tests_properties(SenTwinLocalShadowAcceptanceTests PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120)
    set_tests_properties(SenTwinPointLightValidationTests PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
    if(TARGET SenTwinPlayerBuildServiceTests AND SENTWIN_DOTNET_EXECUTABLE)
        add_test(NAME SenTwinPbrPlayerPublicationTests COMMAND "${CMAKE_COMMAND}"
            -DSOURCE_ROOT=${CMAKE_SOURCE_DIR} -DBUILD_ROOT=${CMAKE_BINARY_DIR}
            -DVALIDATOR=$<TARGET_FILE:SenTwinPlayerBuildServiceTests>
            -DSHADER_VALIDATOR=$<TARGET_FILE:SenTwinPointLightValidationTests>
            -P "${CMAKE_SOURCE_DIR}/tests/build/RunPbrPublication.cmake" CONFIGURATIONS Debug)
        set_tests_properties(SenTwinPbrPlayerPublicationTests PROPERTIES TIMEOUT 250)
        add_test(NAME SenTwinLocalLightPlayerPublicationTests COMMAND "${CMAKE_COMMAND}"
            -DSOURCE_ROOT=${CMAKE_SOURCE_DIR} -DBUILD_ROOT=${CMAKE_BINARY_DIR}
            -DVALIDATOR=$<TARGET_FILE:SenTwinPlayerBuildServiceTests>
            -DSHADER_VALIDATOR=$<TARGET_FILE:SenTwinPointLightValidationTests>
            -P "${CMAKE_SOURCE_DIR}/tests/build/RunLocalLightPublication.cmake"
            CONFIGURATIONS Debug)
        set_tests_properties(SenTwinLocalLightPlayerPublicationTests PROPERTIES TIMEOUT 250)
        add_test(NAME SenTwinLocalShadowPlayerPublicationTests COMMAND "${CMAKE_COMMAND}"
            -DSOURCE_ROOT=${CMAKE_SOURCE_DIR} -DBUILD_ROOT=${CMAKE_BINARY_DIR}
            -DVALIDATOR=$<TARGET_FILE:SenTwinPlayerBuildServiceTests>
            -DSHADER_VALIDATOR=$<TARGET_FILE:SenTwinPointLightValidationTests>
            -DSHADOW_VALIDATOR=$<TARGET_FILE:SenTwinEnvironmentSessionValidationTests>
            -P "${CMAKE_SOURCE_DIR}/tests/build/RunLocalLightPublication.cmake" CONFIGURATIONS Debug)
        set_tests_properties(SenTwinLocalShadowPlayerPublicationTests PROPERTIES TIMEOUT 300)
    endif()

    add_executable(SenTwinDirectionalShadowMaterialTests
        tests/scene/DirectionalShadowMaterialTests.cpp
        src/scene/DirectionalShadowMaterial.cpp
        src/scene/GameObjectId.cpp
        src/assets/core/AssetBounds.cpp)
    target_include_directories(SenTwinDirectionalShadowMaterialTests PRIVATE src)
    target_link_libraries(SenTwinDirectionalShadowMaterialTests PRIVATE glm::glm)
    add_test(NAME SenTwinDirectionalShadowMaterialTests
        COMMAND SenTwinDirectionalShadowMaterialTests)

    add_executable(SenTwinShadowCasterCollectorTests
        tests/scene/ShadowCasterCollectorTests.cpp
        src/scene/ShadowCasterCollector.cpp
        src/scene/Frustum.cpp
        src/scene/GameObjectId.cpp
        src/assets/core/AssetBounds.cpp)
    target_include_directories(SenTwinShadowCasterCollectorTests PRIVATE src)
    target_link_libraries(SenTwinShadowCasterCollectorTests PRIVATE glm::glm)
    add_test(NAME SenTwinShadowCasterCollectorTests
        COMMAND SenTwinShadowCasterCollectorTests)

    add_executable(SenTwinVulkanDirectionalShadowSystemTests
        tests/rhi/VulkanDirectionalShadowSystemTests.cpp
        src/rhi/vulkan/VulkanDirectionalShadowSystem.cpp
        src/rhi/vulkan/VulkanDirectionalShadowDepthPass.cpp
        src/VulkanBufferUtils.cpp
        src/scene/LocalLightViewBuilder.cpp src/scene/Frustum.cpp
        src/scene/GameObjectId.cpp
        src/assets/core/AssetBounds.cpp)
    target_include_directories(SenTwinVulkanDirectionalShadowSystemTests PRIVATE src)
    target_link_libraries(SenTwinVulkanDirectionalShadowSystemTests PRIVATE Vulkan::Vulkan glfw)
    add_test(NAME SenTwinVulkanDirectionalShadowSystemTests
        COMMAND SenTwinVulkanDirectionalShadowSystemTests)
    add_executable(SenTwinLocalShadowResourceTests tests/rhi/LocalShadowResourceTests.cpp
        src/rhi/vulkan/VulkanLocalShadowResources.cpp src/rhi/vulkan/VulkanDirectionalShadowSystem.cpp
        src/rhi/vulkan/VulkanDirectionalShadowDepthPass.cpp src/VulkanBufferUtils.cpp
        src/scene/LocalLightViewBuilder.cpp src/scene/Frustum.cpp src/scene/GameObjectId.cpp src/assets/core/AssetBounds.cpp)
    target_include_directories(SenTwinLocalShadowResourceTests PRIVATE src)
    target_link_libraries(SenTwinLocalShadowResourceTests PRIVATE Vulkan::Vulkan glfw)
    add_test(NAME SenTwinLocalShadowResourceTests COMMAND SenTwinLocalShadowResourceTests)

    add_executable(SenTwinVulkanAssetPreviewRendererTests
        src/rhi/vulkan/VulkanViewDisplaySystem.cpp
        src/editor/preview/ModelPreviewProvider.cpp
        tests/rhi/VulkanAssetPreviewRendererTests.cpp
        src/rhi/vulkan/preview/PreviewRenderTarget.cpp
        src/rhi/vulkan/preview/VulkanAssetPreviewRenderer.cpp
        src/editor/preview/AssetPreviewRegistry.cpp
        src/assets/core/AssetBounds.cpp
        src/VulkanBufferUtils.cpp)
    target_include_directories(SenTwinVulkanAssetPreviewRendererTests PRIVATE src)
    target_link_libraries(SenTwinVulkanAssetPreviewRendererTests PRIVATE
        Vulkan::Vulkan glm::glm)
    add_test(NAME SenTwinVulkanAssetPreviewRendererTests
        COMMAND SenTwinVulkanAssetPreviewRendererTests)

    add_executable(SenTwinModelPreviewValidationTests
        src/rhi/vulkan/GpuTexture.cpp
        src/rhi/vulkan/GpuUploadQueue.cpp src/rhi/vulkan/StagingBufferPool.cpp src/core/Log.cpp
        ${SENTWIN_ENVIRONMENT_ARTIFACT_SOURCES}
        src/rhi/vulkan/VulkanViewDisplaySystem.cpp
        src/editor/preview/MaterialPreviewProvider.cpp
        src/assets/material/CpuMaterialAsset.cpp
        src/rhi/vulkan/preview/VulkanModelPreviewPublication.cpp
        src/editor/preview/AssetPreviewService.cpp
        src/editor/preview/AssetPreviewRegistry.cpp
        tests/rhi/ModelPreviewValidationTests.cpp
        src/rhi/vulkan/preview/VulkanAssetPreviewRenderer.cpp
        src/rhi/vulkan/preview/PreviewRenderTarget.cpp
        src/editor/preview/ModelPreviewProvider.cpp
        src/assets/core/AssetBounds.cpp src/VulkanBufferUtils.cpp)
    target_include_directories(SenTwinModelPreviewValidationTests PRIVATE src)
    target_link_libraries(SenTwinModelPreviewValidationTests PRIVATE Vulkan::Vulkan glm::glm nlohmann_json::nlohmann_json glfw spdlog::spdlog)
    target_compile_definitions(SenTwinModelPreviewValidationTests PRIVATE PREVIEW_SHADER_DIR="${SHADER_BINARY_DIR}" PREVIEW_ENV_DIR="${SENTWIN_PREVIEW_ENVIRONMENT_DIR}")
    add_dependencies(SenTwinModelPreviewValidationTests CompileShaders SenTwinPreviewEnvironment)
    add_test(NAME SenTwinModelPreviewValidationTests COMMAND SenTwinModelPreviewValidationTests)
    set_tests_properties(SenTwinModelPreviewValidationTests PROPERTIES SKIP_RETURN_CODE 77)

    add_executable(SenTwinRuntimeBehaviorRegistryTests
        tests/runtime/RuntimeBehaviorRegistryTests.cpp
        src/runtime/RuntimeBehaviorRegistry.cpp
        src/runtime/RuntimeBehavior.cpp
        src/scene/BehaviorComponent.cpp
        src/scene/ComponentProperty.cpp
        src/scene/GameObjectId.cpp
        src/scene/Transform.cpp
        src/editor/PlayModeIdentity.cpp)
    target_include_directories(SenTwinRuntimeBehaviorRegistryTests PRIVATE src)
    target_link_libraries(SenTwinRuntimeBehaviorRegistryTests PRIVATE glm::glm)
    add_test(NAME SenTwinRuntimeBehaviorRegistryTests
        COMMAND SenTwinRuntimeBehaviorRegistryTests)

    add_executable(SenTwinRuntimeBehaviorWorldTests
        tests/runtime/RuntimeBehaviorWorldTests.cpp
        src/PrimitiveMeshFactory.cpp
        ${SENTWIN_CORE_SOURCES}
        ${SENTWIN_ASSET_SOURCES}
        ${SENTWIN_SCENE_SOURCES}
        src/runtime/RuntimeBehavior.cpp
        src/runtime/RuntimeBehaviorRegistry.cpp
        src/runtime/RuntimeBehaviorWorld.cpp
        src/runtime/ScriptRuntime.cpp
        src/runtime/RotatorBehavior.cpp
        src/runtime/ValidationBehaviors.cpp
        src/editor/PlayModeIdentity.cpp
        src/rhi/vulkan/GpuBuffer.cpp
        src/rhi/vulkan/GpuMesh.cpp
        src/rhi/vulkan/GpuPageAllocator.cpp
        src/rhi/vulkan/GpuUploadQueue.cpp
        src/rhi/vulkan/StagingBufferPool.cpp
        src/rhi/vulkan/VulkanBufferPagePool.cpp
        src/VulkanBufferUtils.cpp
        src/VulkanMesh.cpp)
    target_include_directories(
        SenTwinRuntimeBehaviorWorldTests PRIVATE src ${STB_INCLUDE_DIR})
    target_link_libraries(
        SenTwinRuntimeBehaviorWorldTests PRIVATE
        Vulkan::Vulkan glfw glm::glm spdlog::spdlog
        nlohmann_json::nlohmann_json SenTwinAssimpImporter Threads::Threads)
    add_test(NAME SenTwinRuntimeBehaviorWorldTests
        COMMAND SenTwinRuntimeBehaviorWorldTests)

    add_executable(SenTwinAddComponentCommandTests
        tests/editor/AddComponentCommandTests.cpp
        src/editor/AddComponentCommand.cpp
        src/editor/EditorCommandStack.cpp
        src/scene/GameObjectId.cpp
        src/scene/ComponentSnapshot.cpp
        src/scene/BehaviorComponent.cpp
        src/scene/CameraComponent.cpp
        src/scene/DirectionalLightComponent.cpp
        src/scene/MeshRendererComponent.cpp
        src/scene/ModelComponent.cpp
        src/scene/TransformComponent.cpp
        src/scene/Transform.cpp)
    target_link_libraries(SenTwinAddComponentCommandTests PRIVATE glm::glm)
    add_test(NAME SenTwinAddComponentCommandTests
        COMMAND SenTwinAddComponentCommandTests)

    add_executable(SenTwinRemoveComponentCommandTests
        tests/editor/RemoveComponentCommandTests.cpp
        src/editor/RemoveComponentCommand.cpp
        src/editor/EditorCommandStack.cpp
        src/scene/GameObjectId.cpp
        src/scene/ComponentSnapshot.cpp
        src/scene/BehaviorComponent.cpp
        src/scene/CameraComponent.cpp
        src/scene/DirectionalLightComponent.cpp
        src/scene/MeshRendererComponent.cpp
        src/scene/ModelComponent.cpp
        src/scene/TransformComponent.cpp
        src/scene/Transform.cpp)
    target_link_libraries(SenTwinRemoveComponentCommandTests PRIVATE glm::glm)
    add_test(NAME SenTwinRemoveComponentCommandTests
        COMMAND SenTwinRemoveComponentCommandTests)

    add_executable(SenTwinPhysicsFoundationTests
        tests/physics/PhysicsFoundationTests.cpp
        src/scene/GameObjectId.cpp)
    target_link_libraries(SenTwinPhysicsFoundationTests PRIVATE SenTwinPhysics)
    add_test(NAME SenTwinPhysicsFoundationTests COMMAND SenTwinPhysicsFoundationTests)
    add_executable(SenTwinPhysicsRuntimeSessionTests
        tests/physics/PhysicsRuntimeSessionTests.cpp
        src/scene/GameObjectId.cpp)
    target_link_libraries(SenTwinPhysicsRuntimeSessionTests PRIVATE SenTwinPhysics)
    add_test(NAME SenTwinPhysicsRuntimeSessionTests COMMAND SenTwinPhysicsRuntimeSessionTests)
    add_executable(SenTwinPhysicsContactTests
        tests/physics/PhysicsContactTests.cpp
        src/scene/GameObjectId.cpp)
    target_link_libraries(SenTwinPhysicsContactTests PRIVATE SenTwinPhysics)
    add_test(NAME SenTwinPhysicsContactTests COMMAND SenTwinPhysicsContactTests)
    add_executable(SenTwinPhysicsSceneBridgeTests
        tests/physics/PhysicsSceneBridgeTests.cpp
        src/physics/PhysicsSceneBridge.cpp
        src/physics/PhysicsScriptAccess.cpp
        src/PrimitiveMeshFactory.cpp
        ${SENTWIN_CORE_SOURCES}
        ${SENTWIN_ASSET_SOURCES}
        ${SENTWIN_SCENE_SOURCES}
        src/rhi/vulkan/GpuBuffer.cpp
        src/rhi/vulkan/GpuMesh.cpp
        src/rhi/vulkan/GpuPageAllocator.cpp
        src/rhi/vulkan/GpuUploadQueue.cpp
        src/rhi/vulkan/StagingBufferPool.cpp
        src/rhi/vulkan/VulkanBufferPagePool.cpp
        src/VulkanBufferUtils.cpp
        src/VulkanMesh.cpp)
    target_include_directories(SenTwinPhysicsSceneBridgeTests PRIVATE src ${STB_INCLUDE_DIR})
    target_link_libraries(SenTwinPhysicsSceneBridgeTests PRIVATE
        SenTwinPhysics Vulkan::Vulkan glfw glm::glm spdlog::spdlog
        nlohmann_json::nlohmann_json SenTwinAssimpImporter Threads::Threads)
    add_test(NAME SenTwinPhysicsSceneBridgeTests COMMAND SenTwinPhysicsSceneBridgeTests)
endif()

# Keep CTest registrations and individual build targets available, but do not
# make F5 / ALL_BUILD compile hundreds of independent regression executables.
# Explicit dependencies of SenTwinAllTestsBuild still build excluded targets.
if(BUILD_TESTING)
    # These focused tests compile the authored serializer without the full asset
    # source set. The v2 texture bindings share the existing CPU validation.
    foreach(_sentwin_material_test IN ITEMS SenTwinInputActionAssetTests
        SenTwinProjectIsolationTests SenTwinMaterialAssetWorkflowTests
        SenTwinBuildSettingsServiceTests SenTwinPlayerBuildPreflightTests SenTwinAssetRegistryTests)
        target_sources(${_sentwin_material_test} PRIVATE src/assets/material/CpuMaterialAsset.cpp)
    endforeach()
    get_property(_sentwin_root_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    set(_sentwin_native_test_targets "")
    foreach(_sentwin_target IN LISTS _sentwin_root_targets)
        get_target_property(_sentwin_target_type "${_sentwin_target}" TYPE)
        if(_sentwin_target_type STREQUAL "EXECUTABLE" AND _sentwin_target MATCHES "^SenTwin.*Tests$")
            list(APPEND _sentwin_native_test_targets "${_sentwin_target}")
            if(NOT SENTWIN_BUILD_TESTS_BY_DEFAULT)
                set_target_properties("${_sentwin_target}" PROPERTIES EXCLUDE_FROM_ALL TRUE)
            endif()
        endif()
    endforeach()
    add_custom_target(SenTwinAllTestsBuild DEPENDS ${_sentwin_native_test_targets})
    find_package(Python3 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME SenTwinBuildWorkflowTests
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/core/BuildWorkflowTests.py"
                "${CMAKE_BINARY_DIR}")
    endif()
endif()

# Test sources use assert() for both checks and fixture setup. Keep those
# expressions active in Release so CTest cannot silently skip setup or hang.
# Apply this only to sources under tests/, not to product sources/targets.
if(BUILD_TESTING AND MSVC)
    file(GLOB_RECURSE SENTWIN_TEST_CPP_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_SOURCE_DIR}/tests/*.cpp")
    # This inert opt-in driver is linked into the Editor and uses explicit
    # require checks. Keep its NDEBUG configuration identical to the host.
    list(REMOVE_ITEM SENTWIN_TEST_CPP_SOURCES
        "${CMAKE_SOURCE_DIR}/tests/editor/ResourceMaintenanceAcceptance.cpp")
    set_source_files_properties(${SENTWIN_TEST_CPP_SOURCES} PROPERTIES
        COMPILE_OPTIONS "$<$<CONFIG:Release>:/UNDEBUG>")
endif()
