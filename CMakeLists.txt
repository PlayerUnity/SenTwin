cmake_minimum_required(VERSION 3.24)

if(POLICY CMP0207)
    cmake_policy(SET CMP0207 NEW)
endif()

project(NexusEngine VERSION 0.1.0 LANGUAGES CXX)

configure_file(
    "${CMAKE_SOURCE_DIR}/cmake/BuildVersion.h.in"
    "${CMAKE_CURRENT_BINARY_DIR}/generated/BuildVersion.h"
    @ONLY)
include_directories("${CMAKE_CURRENT_BINARY_DIR}/generated")

include(CTest)

# Managed projects are intentionally isolated from the native default build.
# Build them explicitly with --target NexusManaged; dotnet/MSBuild then performs
# project-level incremental evaluation, so native source edits do not rebuild C#.
set(NEXUS_MANAGED_SOLUTION
    "${CMAKE_CURRENT_SOURCE_DIR}/managed/Nexus.Managed.slnx")
set(NEXUS_MANAGED_TEST_PROJECT
    "${CMAKE_CURRENT_SOURCE_DIR}/managed/Nexus.ScriptTests/Nexus.ScriptTests.csproj")
find_program(NEXUS_DOTNET_EXECUTABLE NAMES dotnet)
if(NEXUS_DOTNET_EXECUTABLE)
    get_filename_component(NEXUS_DEVELOPMENT_DOTNET_ROOT
        "${NEXUS_DOTNET_EXECUTABLE}" DIRECTORY)
    file(TO_CMAKE_PATH "${NEXUS_DEVELOPMENT_DOTNET_ROOT}"
        NEXUS_DEVELOPMENT_DOTNET_ROOT)
endif()

if(WIN32)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(ARM64|arm64|aarch64)$")
        set(NEXUS_DOTNET_HOST_RID "win-arm64")
    elseif(CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(NEXUS_DOTNET_HOST_RID "win-x64")
    else()
        set(NEXUS_DOTNET_HOST_RID "win-x86")
    endif()
    set(NEXUS_HOSTFXR_FILENAME "hostfxr.dll")
    # Use the DLL import library. The static libnethost archive is built with
    # the release CRT and is therefore not ABI-compatible with MSVC Debug.
    set(NEXUS_NETHOST_LIBRARY_FILENAME "nethost.lib")
    set(NEXUS_NETHOST_RUNTIME_FILENAME "nethost.dll")
elseif(APPLE)
    set(NEXUS_DOTNET_HOST_RID "osx-x64")
    set(NEXUS_HOSTFXR_FILENAME "libhostfxr.dylib")
    set(NEXUS_NETHOST_LIBRARY_FILENAME "libnethost.a")
else()
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(ARM64|arm64|aarch64)$")
        set(NEXUS_DOTNET_HOST_RID "linux-arm64")
    else()
        set(NEXUS_DOTNET_HOST_RID "linux-x64")
    endif()
    set(NEXUS_HOSTFXR_FILENAME "libhostfxr.so")
    set(NEXUS_NETHOST_LIBRARY_FILENAME "libnethost.a")
endif()

if(NEXUS_DOTNET_EXECUTABLE)
    file(GLOB NEXUS_DOTNET_HOST_PACKS LIST_DIRECTORIES true
        "${NEXUS_DEVELOPMENT_DOTNET_ROOT}/packs/Microsoft.NETCore.App.Host.${NEXUS_DOTNET_HOST_RID}/*")
    list(SORT NEXUS_DOTNET_HOST_PACKS COMPARE NATURAL ORDER DESCENDING)
    foreach(NEXUS_DOTNET_HOST_PACK IN LISTS NEXUS_DOTNET_HOST_PACKS)
        set(NEXUS_DOTNET_HOST_NATIVE_DIR
            "${NEXUS_DOTNET_HOST_PACK}/runtimes/${NEXUS_DOTNET_HOST_RID}/native")
        if(EXISTS "${NEXUS_DOTNET_HOST_NATIVE_DIR}/nethost.h" AND
           EXISTS "${NEXUS_DOTNET_HOST_NATIVE_DIR}/${NEXUS_NETHOST_LIBRARY_FILENAME}")
            break()
        endif()
        unset(NEXUS_DOTNET_HOST_NATIVE_DIR)
    endforeach()
    file(GLOB NEXUS_DEVELOPMENT_HOSTFXR_CANDIDATES
        "${NEXUS_DEVELOPMENT_DOTNET_ROOT}/host/fxr/*/${NEXUS_HOSTFXR_FILENAME}")
    list(SORT NEXUS_DEVELOPMENT_HOSTFXR_CANDIDATES
        COMPARE NATURAL ORDER DESCENDING)
endif()

if(NOT NEXUS_DOTNET_HOST_NATIVE_DIR OR
   NOT NEXUS_DEVELOPMENT_HOSTFXR_CANDIDATES)
    message(FATAL_ERROR
        ".NET 10 Hosting Pack with nethost and hostfxr is required to build Nexus DotNetHost")
endif()
list(GET NEXUS_DEVELOPMENT_HOSTFXR_CANDIDATES 0
    NEXUS_DEVELOPMENT_HOSTFXR_PATH)

set(NEXUS_SCRIPT_API_VERSION "1.0.0" CACHE STRING
    "Public Nexus.ScriptCore API version recorded in EditorManifest")
set(NEXUS_DOTNET_RUNTIME_VERSION "" CACHE STRING
    "Private Microsoft.NETCore.App 10 runtime version packaged with NexusEditor")
if(NOT NEXUS_DOTNET_RUNTIME_VERSION)
    file(GLOB NEXUS_DOTNET_10_RUNTIME_CANDIDATES LIST_DIRECTORIES true
        "${NEXUS_DEVELOPMENT_DOTNET_ROOT}/shared/Microsoft.NETCore.App/10.*")
    list(SORT NEXUS_DOTNET_10_RUNTIME_CANDIDATES
        COMPARE NATURAL ORDER DESCENDING)
    if(NOT NEXUS_DOTNET_10_RUNTIME_CANDIDATES)
        message(FATAL_ERROR
            ".NET 10 Microsoft.NETCore.App runtime is required to package NexusEditor")
    endif()
    list(GET NEXUS_DOTNET_10_RUNTIME_CANDIDATES 0
        NEXUS_DOTNET_RUNTIME_SOURCE_DIR)
    get_filename_component(NEXUS_DOTNET_RUNTIME_VERSION
        "${NEXUS_DOTNET_RUNTIME_SOURCE_DIR}" NAME)
else()
    set(NEXUS_DOTNET_RUNTIME_SOURCE_DIR
        "${NEXUS_DEVELOPMENT_DOTNET_ROOT}/shared/Microsoft.NETCore.App/${NEXUS_DOTNET_RUNTIME_VERSION}")
endif()
set(NEXUS_DOTNET_HOSTFXR_SOURCE_DIR
    "${NEXUS_DEVELOPMENT_DOTNET_ROOT}/host/fxr/${NEXUS_DOTNET_RUNTIME_VERSION}")
if(NOT EXISTS "${NEXUS_DOTNET_RUNTIME_SOURCE_DIR}" OR
   NOT EXISTS "${NEXUS_DOTNET_HOSTFXR_SOURCE_DIR}/${NEXUS_HOSTFXR_FILENAME}")
    message(FATAL_ERROR
        "Private .NET runtime ${NEXUS_DOTNET_RUNTIME_VERSION} must contain matching Microsoft.NETCore.App and hostfxr")
endif()

file(GLOB_RECURSE NEXUS_MANAGED_INPUTS CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/managed/*.cs"
    "${CMAKE_CURRENT_SOURCE_DIR}/managed/*.csproj"
    "${CMAKE_CURRENT_SOURCE_DIR}/managed/*.props"
    "${CMAKE_CURRENT_SOURCE_DIR}/managed/*.slnx"
    "${CMAKE_CURRENT_SOURCE_DIR}/tools/Nexus.ScriptCompiler/*.cs"
    "${CMAKE_CURRENT_SOURCE_DIR}/tools/Nexus.ScriptCompiler/*.csproj")

if(NEXUS_DOTNET_EXECUTABLE)
    add_custom_target(NexusManaged
        COMMAND "${NEXUS_DOTNET_EXECUTABLE}" build
            "${NEXUS_MANAGED_SOLUTION}"
            --configuration "$<IF:$<BOOL:$<CONFIG>>,$<CONFIG>,Debug>"
            --nologo
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        SOURCES ${NEXUS_MANAGED_INPUTS}
        COMMENT "Building Nexus managed projects (incremental)"
        VERBATIM)

    add_custom_target(NexusManagedTests
        COMMAND "${NEXUS_DOTNET_EXECUTABLE}" run
            --project "${NEXUS_MANAGED_TEST_PROJECT}"
            --configuration "$<IF:$<BOOL:$<CONFIG>>,$<CONFIG>,Debug>"
            --no-build
            --nologo
        DEPENDS NexusManaged
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        COMMENT "Running Nexus managed tests"
        VERBATIM)

    # This staging target is intentionally not part of the default native build.
    # It is invoked by the formal Editor package target, and dotnet publish keeps
    # its own project-level incremental state between package builds.
    set(NEXUS_MANAGED_PACKAGE_ROOT
        "${CMAKE_CURRENT_BINARY_DIR}/managed-package/$<CONFIG>")
    add_custom_target(NexusManagedDistribution
        COMMAND "${CMAKE_COMMAND}" -E make_directory
            "${NEXUS_MANAGED_PACKAGE_ROOT}/Managed"
            "${NEXUS_MANAGED_PACKAGE_ROOT}/Tools/Nexus.ScriptCompiler"
        COMMAND "${NEXUS_DOTNET_EXECUTABLE}" publish
            "${CMAKE_CURRENT_SOURCE_DIR}/managed/Nexus.ScriptHost/Nexus.ScriptHost.csproj"
            --configuration "$<IF:$<BOOL:$<CONFIG>>,$<CONFIG>,Release>"
            --no-self-contained
            --output "${NEXUS_MANAGED_PACKAGE_ROOT}/Managed"
            --nologo
        COMMAND "${NEXUS_DOTNET_EXECUTABLE}" publish
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/Nexus.ScriptCompiler/Nexus.ScriptCompiler.csproj"
            --configuration "$<IF:$<BOOL:$<CONFIG>>,$<CONFIG>,Release>"
            --no-self-contained
            --output "${NEXUS_MANAGED_PACKAGE_ROOT}/Tools/Nexus.ScriptCompiler"
            --nologo
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        SOURCES ${NEXUS_MANAGED_INPUTS}
        COMMENT "Staging managed Editor distribution (incremental)"
        VERBATIM)

    if(BUILD_TESTING)
        add_test(NAME NexusManagedTests
            COMMAND "${NEXUS_DOTNET_EXECUTABLE}" run
                --project "${NEXUS_MANAGED_TEST_PROJECT}"
                --configuration "$<IF:$<BOOL:$<CONFIG>>,$<CONFIG>,Debug>"
                --nologo)
        set_tests_properties(NexusManagedTests PROPERTIES LABELS Managed)
    endif()
else()
    add_custom_target(NexusManaged
        COMMAND "${CMAKE_COMMAND}" -E echo
            "dotnet was not found; install the .NET 10 SDK to build NexusManaged"
        COMMAND "${CMAKE_COMMAND}" -E false
        VERBATIM)
    add_custom_target(NexusManagedDistribution DEPENDS NexusManaged)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_library(NexusRuntimeHostServices STATIC
    src/runtime/RuntimeIdentity.h
    src/runtime/RuntimeResourcePaths.h
    src/runtime/ScriptAssemblyCatalog.h
    src/runtime/RuntimeServiceLifecycle.h
    src/runtime/RuntimeServiceLifecycle.cpp)
target_include_directories(NexusRuntimeHostServices PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")
if(MSVC)
    # Visual Studio may compile several translation units from one target in
    # parallel even when the outer build uses -j 1. Serialize access to each
    # target's program database to avoid intermittent C1041 failures.
    add_compile_options(/utf-8 /FS)
endif()

add_library(NexusDotNetHost STATIC
    src/runtime/DotNetHost.h
    src/runtime/DotNetHost.cpp
    src/runtime/NativeManagedBridge.h
    src/runtime/NativeManagedBridge.cpp
    src/scene/GameObjectId.cpp
    src/input/InputActionSnapshot.cpp
    src/input/InputActionRuntime.cpp
    src/input/InputDeviceState.cpp)
target_include_directories(NexusDotNetHost
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src"
    PRIVATE "${NEXUS_DOTNET_HOST_NATIVE_DIR}")
if(NOT WIN32)
    target_compile_definitions(NexusDotNetHost PRIVATE NETHOST_USE_AS_STATIC)
endif()
target_link_libraries(NexusDotNetHost PRIVATE
    "${NEXUS_DOTNET_HOST_NATIVE_DIR}/${NEXUS_NETHOST_LIBRARY_FILENAME}"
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

# The managed host adapter translates callback-scoped RuntimeBehavior values
# and transform mutations, but remains renderer/Vulkan independent.
target_link_libraries(NexusDotNetHost PRIVATE
    glm::glm nlohmann_json::nlohmann_json)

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
    "${SHADER_SOURCE_DIR}/selection_mask.vert"
    "${SHADER_SOURCE_DIR}/selection_mask.frag"
    "${SHADER_SOURCE_DIR}/selection_outline.frag"
    "${SHADER_SOURCE_DIR}/mesh.vert"
    "${SHADER_SOURCE_DIR}/mesh.frag"
    "${SHADER_SOURCE_DIR}/procedural_sky.vert"
    "${SHADER_SOURCE_DIR}/procedural_sky.frag"
    "${SHADER_SOURCE_DIR}/grid.vert"
    "${SHADER_SOURCE_DIR}/grid.frag"
    "${SHADER_SOURCE_DIR}/runtime_ui_rect.vert"
    "${SHADER_SOURCE_DIR}/runtime_ui_rect.frag"
    "${SHADER_SOURCE_DIR}/runtime_ui_text.vert"
    "${SHADER_SOURCE_DIR}/runtime_ui_text.frag"
    "${SHADER_SOURCE_DIR}/runtime_ui_texture.vert"
    "${SHADER_SOURCE_DIR}/runtime_ui_texture.frag"
    "${SHADER_SOURCE_DIR}/asset_preview_model.vert"
    "${SHADER_SOURCE_DIR}/asset_preview_model.frag"
    "${SHADER_SOURCE_DIR}/shadow_depth.vert"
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
        DEPENDS "${SHADER_SOURCE}"
        COMMENT "Compiling shader ${SHADER_NAME}"
        VERBATIM
    )

    list(APPEND SHADER_BINARIES "${SHADER_BINARY}")
endforeach()

add_custom_target(CompileShaders DEPENDS ${SHADER_BINARIES})

set(NEXUS_CORE_SOURCES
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

set(NEXUS_SHARED_RUNTIME_SOURCES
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

set(NEXUS_EDITOR_SOURCES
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
    src/editor/PrefabInstanceCommand.h
    src/editor/PrefabInstanceCommand.cpp
    src/editor/ReparentGameObjectCommand.h
    src/editor/ReparentGameObjectCommand.cpp
    src/editor/ScenePickingPolicy.h
    src/editor/EditorTaskViewModel.h
    src/editor/EditorTaskViewModel.cpp
    src/editor/EditorBackgroundTasksPanel.h
    src/editor/EditorBackgroundTasksPanel.cpp
    src/editor/EditorSceneSession.h
    src/editor/EditorSceneSession.cpp
    src/editor/EditorSceneDocumentState.h
    src/editor/EditorSceneDocumentState.cpp
    src/editor/EditorHierarchyFilter.h
    src/editor/EditorHierarchyFilter.cpp
    src/editor/EditorTheme.h
    src/editor/EditorTheme.cpp
    src/editor/HierarchyPresentation.cpp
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

set(NEXUS_INPUT_SOURCES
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

set(NEXUS_ASSET_SOURCES
    src/assets/AssetHandle.h
    src/assets/core/AssetBounds.h
    src/assets/core/AssetBounds.cpp
    src/assets/core/AssetCoordinateSystem.h
    src/assets/core/AssetRef.h
    src/assets/artifact/ArtifactHeader.h
    src/assets/artifact/ArtifactHeader.cpp
    src/assets/artifact/ModelArtifact.h
    src/assets/artifact/ModelArtifact.cpp
    src/assets/artifact/ModelContainerArtifact.h
    src/assets/artifact/ModelContainerArtifact.cpp
    src/assets/artifact/PersistentArtifactRegistry.h
    src/assets/artifact/PersistentArtifactRegistry.cpp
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

set(NEXUS_INPUT_ASSET_SOURCES
    src/assets/input/InputActionAssetSerializer.h
    src/assets/input/InputActionAssetSerializer.cpp
    src/assets/input/InputActionAssetLoadService.h
    src/assets/input/InputActionAssetLoadService.cpp
)

set(NEXUS_SCENE_SOURCES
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
    src/scene/DirectionalLightComponent.cpp
    src/scene/DirectionalShadowViewBuilder.h
    src/scene/DirectionalShadowViewBuilder.cpp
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

set(NEXUS_VULKAN_SOURCES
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

set(NEXUS_RUNTIME_UI_SOURCES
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
list(APPEND NEXUS_RUNTIME_UI_SOURCES
    src/runtime/ui/SceneUIButtonHitRouting.h)
list(APPEND NEXUS_RUNTIME_UI_SOURCES
    src/runtime/ui/UIDrawCommand.h
    src/runtime/ui/UIDrawCommand.cpp
    src/runtime/ui/UIHitTester.h
    src/runtime/ui/UIHitTester.cpp
    src/runtime/ui/RuntimeUIPointerEventSystem.h
    src/runtime/ui/RuntimeUIPointerEventSystem.cpp
    src/runtime/ui/RuntimeUIKeyboardEventSystem.h
    src/runtime/ui/RuntimeUIKeyboardEventSystem.cpp)

set(NEXUS_PLATFORM_SOURCES
    src/platform/window/IWindow.h
    src/platform/window/GlfwWindow.h
    src/platform/window/GlfwWindow.cpp
)

if(WIN32)
    file(TO_NATIVE_PATH
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/editor/icons/application.ico"
        NEXUS_ICON_NATIVE_PATH
    )
    string(REPLACE "\\" "\\\\" NEXUS_ICON_PATH "${NEXUS_ICON_NATIVE_PATH}")
    configure_file(
        src/platform/window/NexusEditor.rc.in
        "${CMAKE_CURRENT_BINARY_DIR}/NexusEditor.rc"
        @ONLY
    )
    list(APPEND NEXUS_PLATFORM_SOURCES
        "${CMAKE_CURRENT_BINARY_DIR}/NexusEditor.rc"
    )
endif()

set(NEXUS_RHI_SOURCES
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
    src/rhi/vulkan/VulkanDirectionalShadowDepthPass.h
    src/rhi/vulkan/VulkanDirectionalShadowDepthPass.cpp
)

add_library(NexusAssimpImporter STATIC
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
target_include_directories(NexusAssimpImporter PRIVATE ${STB_INCLUDE_DIR})
target_link_libraries(
    NexusAssimpImporter
    PRIVATE
        assimp::assimp
        glm::glm
        meshoptimizer::meshoptimizer
        nlohmann_json::nlohmann_json)

# Runtime-agnostic physics foundation. Jolt symbols stay in the backend TU;
# neither Scene nor Editor headers include Jolt.
add_library(NexusPhysics STATIC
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
target_include_directories(NexusPhysics PUBLIC src)
target_link_libraries(NexusPhysics PRIVATE Jolt::Jolt)

add_executable(NexusEditor
    src/main.cpp
    ${NEXUS_CORE_SOURCES}
    ${NEXUS_SHARED_RUNTIME_SOURCES}
    ${NEXUS_EDITOR_SOURCES}
    ${NEXUS_INPUT_SOURCES}
    ${NEXUS_INPUT_ASSET_SOURCES}
    ${NEXUS_ASSET_SOURCES}
    ${NEXUS_SCENE_SOURCES}
    ${NEXUS_RUNTIME_UI_SOURCES}
    ${NEXUS_VULKAN_SOURCES}
    ${NEXUS_PLATFORM_SOURCES}
    ${NEXUS_RHI_SOURCES}
)
target_include_directories(NexusEditor PRIVATE ${STB_INCLUDE_DIR})
if(MSVC)
    set_source_files_properties(src/editor/EditorLayer.cpp PROPERTIES COMPILE_OPTIONS /bigobj)
endif()

# Standalone bootstrap: explicit source list, NOT the Editor/Core aggregate.
# Independent Player host: published Scene services, no Editor layer/bootstrap.
if(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 8 AND
   NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(ARM64|arm64|aarch64)$" AND
   NOT CMAKE_GENERATOR_PLATFORM MATCHES "[Aa][Rr][Mm]")
    add_library(NexusPlayerPackage STATIC
        src/player/PlayerManifest.h src/player/PlayerManifest.cpp
        src/assets/registry/AssetRegistryEntry.cpp)
    target_include_directories(NexusPlayerPackage PUBLIC src)
    target_link_libraries(NexusPlayerPackage PUBLIC nlohmann_json::nlohmann_json PRIVATE bcrypt)
    if(MSVC)
        target_compile_options(NexusPlayerPackage PRIVATE /utf-8)
    endif()
    target_link_libraries(NexusEditor PRIVATE NexusPlayerPackage)
    add_library(NexusPlayerStartup STATIC
        src/player/PlayerRuntimeContext.h src/player/PlayerRuntimeContext.cpp)
    target_include_directories(NexusPlayerStartup PUBLIC src)
    target_link_libraries(NexusPlayerStartup PUBLIC NexusPlayerPackage PRIVATE nlohmann_json::nlohmann_json)
    target_link_libraries(NexusEditor PRIVATE NexusPlayerStartup)
    add_library(NexusPlayerSceneServices STATIC
        src/player/PlayerSceneSession.cpp
        src/assets/input/InputActionAssetSerializer.cpp
        src/core/ProjectContext.cpp src/core/Log.cpp src/Camera.cpp src/PrimitiveMeshFactory.cpp
        ${NEXUS_ASSET_SOURCES} ${NEXUS_SCENE_SOURCES} ${NEXUS_SHARED_RUNTIME_SOURCES}
        ${NEXUS_RUNTIME_UI_SOURCES} ${NEXUS_INPUT_SOURCES}
        src/rhi/vulkan/GpuBuffer.cpp src/rhi/vulkan/GpuMesh.cpp
        src/rhi/vulkan/GpuPageAllocator.cpp src/rhi/vulkan/GpuUploadQueue.cpp
        src/rhi/vulkan/StagingBufferPool.cpp src/rhi/vulkan/VulkanBufferPagePool.cpp
        src/VulkanBufferUtils.cpp src/VulkanMesh.cpp)
    target_include_directories(NexusPlayerSceneServices PUBLIC src PRIVATE ${STB_INCLUDE_DIR})
    target_link_libraries(NexusPlayerSceneServices PUBLIC NexusPlayerStartup NexusPhysics NexusDotNetHost
        Vulkan::Vulkan glfw glm::glm spdlog::spdlog_header_only fmt::fmt-header-only nlohmann_json::nlohmann_json
        NexusAssimpImporter Threads::Threads shell32 ole32 bcrypt)
    add_executable(NexusPlayer
        src/player/PlayerMain.cpp src/player/PlayerClearWindow.h src/player/PlayerClearWindow.cpp
        src/VulkanContext.cpp src/VulkanSwapchain.cpp
        src/platform/window/GlfwWindow.cpp)
    # Same scene streaming/LOD/Chunk/Hi-Z/Shadow/UI implementation, with the
    # Editor host partition compiled out. No ImGui or EditorLayer link.
    set(NEXUS_PLAYER_RENDER_SOURCES ${NEXUS_RHI_SOURCES})
    list(FILTER NEXUS_PLAYER_RENDER_SOURCES EXCLUDE REGEX "/preview/|/null/|VulkanRhiRenderer|GpuBuffer|GpuMesh\\.|GpuPageAllocator|GpuUploadQueue|StagingBufferPool|VulkanBufferPagePool")
    target_sources(NexusPlayer PRIVATE ${NEXUS_PLAYER_RENDER_SOURCES}
        src/VulkanRenderer.cpp src/VulkanOffscreenRenderTarget.cpp
        src/editor/EditorCamera.cpp src/player/PlayerSceneWindow.cpp src/player/PlayerVulkanPresentation.cpp)
    target_compile_definitions(NexusPlayer PRIVATE NEXUS_STANDALONE_RENDERER=1)
    target_include_directories(NexusPlayer PRIVATE src)
    target_link_libraries(NexusPlayer PRIVATE NexusPlayerSceneServices delayimp)
    set_target_properties(NexusPlayer PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/Player/$<CONFIG>"
        VS_DEBUGGER_WORKING_DIRECTORY "$<TARGET_FILE_DIR:NexusPlayer>")
    if(MSVC)
        target_compile_options(NexusPlayer PRIVATE /utf-8)
        target_compile_options(NexusPlayerStartup PRIVATE /utf-8)
        target_link_options(NexusPlayer PRIVATE /DELAYLOAD:glfw3.dll /DELAYLOAD:vulkan-1.dll
            /DELAYLOAD:nethost.dll)
    endif()
    configure_file(cmake/PlayerManifest.json.in "${CMAKE_CURRENT_BINARY_DIR}/PlayerManifest.ClearOnly.json" @ONLY)
    get_filename_component(NEXUS_PLAYER_VULKAN_LIB_DIR "${Vulkan_LIBRARY}" DIRECTORY)
    find_file(NEXUS_PLAYER_VULKAN_LOADER NAMES vulkan-1.dll
        HINTS "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin"
            "$ENV{VULKAN_SDK}/Bin" "${NEXUS_PLAYER_VULKAN_LIB_DIR}/../Bin"
        NO_DEFAULT_PATH REQUIRED)
    foreach(_player_license IN ITEMS glfw3 spdlog fmt vulkan-loader joltphysics)
        set(_license_file "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/${_player_license}/copyright")
        if(NOT EXISTS "${_license_file}")
            message(FATAL_ERROR "Player runtime license notice is missing: ${_license_file}")
        endif()
    endforeach()
    add_dependencies(NexusPlayer CompileShaders)
    add_custom_command(TARGET NexusPlayer POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:NexusPlayer>/Data/Shaders"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_BINARY_DIR}/PlayerManifest.ClearOnly.json"
            "$<TARGET_FILE_DIR:NexusPlayer>/PlayerManifest.json"
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${SHADER_BINARY_DIR}"
            "$<TARGET_FILE_DIR:NexusPlayer>/Data/Shaders"
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:NexusPlayer>/Data/Fonts"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/assets/editor/fonts/Inter-Regular.otf"
            "$<TARGET_FILE_DIR:NexusPlayer>/Data/Fonts"
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:NexusPlayer>/Data/Licenses"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/assets/editor/fonts/Inter-OFL.txt"
            "$<TARGET_FILE_DIR:NexusPlayer>/Data/Licenses/Inter-OFL.txt"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${NEXUS_DEVELOPMENT_DOTNET_ROOT}/LICENSE.txt"
            "$<TARGET_FILE_DIR:NexusPlayer>/Data/Licenses/dotnet-LICENSE.txt"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${NEXUS_DEVELOPMENT_DOTNET_ROOT}/ThirdPartyNotices.txt"
            "$<TARGET_FILE_DIR:NexusPlayer>/Data/Licenses/dotnet-ThirdPartyNotices.txt"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/glfw3/copyright"
            "$<TARGET_FILE_DIR:NexusPlayer>/Data/Licenses/glfw3.txt"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/spdlog/copyright"
            "$<TARGET_FILE_DIR:NexusPlayer>/Data/Licenses/spdlog.txt"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/fmt/copyright"
            "$<TARGET_FILE_DIR:NexusPlayer>/Data/Licenses/fmt.txt"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/vulkan-loader/copyright"
            "$<TARGET_FILE_DIR:NexusPlayer>/Data/Licenses/vulkan-loader.txt"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/joltphysics/copyright"
            "$<TARGET_FILE_DIR:NexusPlayer>/Data/Licenses/Jolt-MIT.txt"
        # vcpkg applocal does not stage delay imports; copy them explicitly.
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:glfw>"
            "$<TARGET_FILE:spdlog::spdlog>" "$<TARGET_FILE:fmt::fmt>" "${NEXUS_PLAYER_VULKAN_LOADER}"
            "${NEXUS_DOTNET_HOST_NATIVE_DIR}/${NEXUS_NETHOST_RUNTIME_FILENAME}"
            "$<TARGET_FILE_DIR:NexusPlayer>"
        COMMENT "Staging standalone Player ClearOnly metadata and compiled shaders" VERBATIM)
    if(BUILD_TESTING)
        add_executable(NexusPlayerSceneSessionTests tests/player/PlayerSceneSessionTests.cpp)
        target_link_libraries(NexusPlayerSceneSessionTests PRIVATE NexusPlayerSceneServices)
        add_test(NAME NexusPlayerSceneSessionTests COMMAND NexusPlayerSceneSessionTests)
        set_tests_properties(NexusPlayerSceneSessionTests PROPERTIES TIMEOUT 60)
        if(NEXUS_DOTNET_EXECUTABLE)
            add_dependencies(NexusPlayerSceneSessionTests NexusManaged)
            target_compile_definitions(NexusPlayerSceneSessionTests PRIVATE
                NEXUS_PLAYER_TEST_DOTNET="${NEXUS_DOTNET_EXECUTABLE}"
                NEXUS_PLAYER_TEST_COMPILER="${CMAKE_SOURCE_DIR}/tools/Nexus.ScriptCompiler/bin/$<CONFIG>/net10.0/Nexus.ScriptCompiler.dll"
                NEXUS_PLAYER_TEST_MANAGED="${CMAKE_SOURCE_DIR}/managed/Nexus.ScriptHost/bin/$<CONFIG>/net10.0"
                NEXUS_PLAYER_TEST_RUNTIME="${NEXUS_DOTNET_RUNTIME_SOURCE_DIR}"
                NEXUS_PLAYER_TEST_FXR="${NEXUS_DOTNET_HOSTFXR_SOURCE_DIR}"
                NEXUS_PLAYER_TEST_RUNTIME_VERSION="${NEXUS_DOTNET_RUNTIME_VERSION}")
            add_test(NAME NexusPlayerManagedLifecycleTests COMMAND NexusPlayerSceneSessionTests --managed)
            set_tests_properties(NexusPlayerManagedLifecycleTests PROPERTIES TIMEOUT 120)
        endif()
        add_executable(NexusPlayerDependencyCollectorTests
            tests/build/PlayerDependencyCollectorTests.cpp src/build/PlayerDependencyCollector.cpp)
        target_link_libraries(NexusPlayerDependencyCollectorTests PRIVATE NexusPlayerSceneServices)
        if(MSVC)
            target_compile_options(NexusPlayerDependencyCollectorTests PRIVATE /utf-8)
        endif()
        add_test(NAME NexusPlayerDependencyCollectorTests COMMAND NexusPlayerDependencyCollectorTests)
        set_tests_properties(NexusPlayerDependencyCollectorTests PROPERTIES TIMEOUT 60)
        if(NEXUS_DOTNET_EXECUTABLE)
            add_executable(NexusPlayerDataBuilderTests
                tests/build/PlayerDataBuilderTests.cpp src/build/PlayerDataBuilder.cpp src/build/PlayerDependencyCollector.cpp)
            target_link_libraries(NexusPlayerDataBuilderTests PRIVATE NexusPlayerSceneServices)
            target_compile_options(NexusPlayerDataBuilderTests PRIVATE /utf-8)
            add_dependencies(NexusPlayerDataBuilderTests NexusManaged)
            add_test(NAME NexusPlayerDataBuilderTests COMMAND NexusPlayerDataBuilderTests
                "${NEXUS_DOTNET_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/Nexus.ScriptCompiler/bin/$<CONFIG>/net10.0/Nexus.ScriptCompiler.dll"
                "${CMAKE_CURRENT_SOURCE_DIR}/managed/Nexus.ScriptCore/bin/$<CONFIG>/net10.0/Nexus.ScriptCore.dll")
            set_tests_properties(NexusPlayerDataBuilderTests PROPERTIES TIMEOUT 90)
        endif()
        add_executable(NexusPlayerStartupTests tests/player/PlayerStartupTests.cpp)
        add_executable(NexusPlayerBuildServiceTests
            tests/build/PlayerBuildServiceTests.cpp src/build/PlayerBuildService.cpp
            src/build/PlayerBuildPreflight.cpp src/build/PlayerDependencyCollector.cpp src/build/PlayerDataBuilder.cpp
            src/core/BuildSettingsService.cpp src/core/ProjectDescriptor.cpp)
        target_link_libraries(NexusPlayerBuildServiceTests PRIVATE NexusPlayerSceneServices)
        target_compile_options(NexusPlayerBuildServiceTests PRIVATE /utf-8)
        add_test(NAME NexusPlayerBuildServiceTests COMMAND NexusPlayerBuildServiceTests)
        set_tests_properties(NexusPlayerBuildServiceTests PROPERTIES TIMEOUT 90)
        add_executable(NexusBuildSettingsBuildControllerTests
            tests/editor/BuildSettingsBuildControllerTests.cpp
            src/editor/BuildSettingsBuildController.cpp
            src/build/PlayerBuildService.cpp src/build/PlayerBuildPreflight.cpp
            src/build/PlayerDependencyCollector.cpp src/build/PlayerDataBuilder.cpp
            src/core/BuildSettingsService.cpp src/core/ProjectDescriptor.cpp)
        target_link_libraries(NexusBuildSettingsBuildControllerTests PRIVATE NexusPlayerSceneServices)
        target_compile_options(NexusBuildSettingsBuildControllerTests PRIVATE /utf-8)
        add_test(NAME NexusBuildSettingsBuildControllerTests COMMAND NexusBuildSettingsBuildControllerTests)
        set_tests_properties(NexusBuildSettingsBuildControllerTests PROPERTIES TIMEOUT 30)
        target_link_libraries(NexusPlayerStartupTests PRIVATE NexusPlayerStartup nlohmann_json::nlohmann_json)
        if(MSVC)
            target_compile_options(NexusPlayerStartupTests PRIVATE /utf-8)
        endif()
        add_test(NAME NexusPlayerStartupTests COMMAND NexusPlayerStartupTests)
        add_test(NAME NexusPlayerHelp COMMAND NexusPlayer --help)
        add_test(NAME NexusPlayerVersion COMMAND NexusPlayer --version)
        set_tests_properties(NexusPlayerHelp NexusPlayerVersion PROPERTIES
            WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" TIMEOUT 10)
        add_test(NAME NexusPlayerInvalidArguments COMMAND NexusPlayer --not-an-option)
        set_tests_properties(NexusPlayerInvalidArguments PROPERTIES WILL_FAIL TRUE TIMEOUT 10)
        add_test(NAME NexusPlayerMissingPackage
            COMMAND ${CMAKE_COMMAND} "-DPLAYER=$<TARGET_FILE:NexusPlayer>"
                "-DTEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/player-startup-process-tests/$<CONFIG>"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/player/PlayerStartupProcessTests.cmake")
        set_tests_properties(NexusPlayerMissingPackage PROPERTIES TIMEOUT 20)
    endif()
endif()

set(NEXUS_HUB_CORE_SOURCES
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

add_executable(NexusHub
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
    ${NEXUS_HUB_CORE_SOURCES}
    src/platform/window/IWindow.h
    src/platform/window/GlfwWindow.h
    src/platform/window/GlfwWindow.cpp
    src/input/InputDeviceState.cpp
    src/input/GlfwInputKeyMap.cpp
    src/input/GLFWPlatformInputBackend.cpp
)

target_link_libraries(NexusHub
    PRIVATE
        glfw
        OpenGL::GL
        spdlog::spdlog
        imgui::imgui
        nlohmann_json::nlohmann_json
        $<IF:$<TARGET_EXISTS:MINIZIP::minizip>,MINIZIP::minizip,MINIZIP::minizipstatic>
        bcrypt
)
if(WIN32)
    target_link_libraries(NexusHub PRIVATE comdlg32 shell32 gdiplus)
endif()

target_compile_definitions(NexusHub
    PRIVATE
        $<$<OR:$<CONFIG:Debug>,$<CONFIG:Release>>:NEXUS_DEVELOPMENT_ROOT="${CMAKE_SOURCE_DIR}">
        $<$<OR:$<CONFIG:Debug>,$<CONFIG:Release>>:NEXUS_DEVELOPMENT_SHADER_DIR="${SHADER_BINARY_DIR}">
        $<$<OR:$<CONFIG:Debug>,$<CONFIG:Release>>:NEXUS_DEVELOPMENT_EDITOR_EXECUTABLE="$<TARGET_FILE:NexusEditor>">
        NEXUS_DEVELOPMENT_BUILD_TYPE="$<CONFIG>"
)

set_property(TARGET NexusHub
    PROPERTY VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
set_property(TARGET NexusHub PROPERTY WIN32_EXECUTABLE TRUE)

target_link_libraries(NexusEditor
    PRIVATE
        NexusRuntimeHostServices
        NexusDotNetHost
        NexusPhysics
        Vulkan::Vulkan
        glfw
        glm::glm
        spdlog::spdlog
        imgui::imgui
        imguizmo::imguizmo
        nlohmann_json::nlohmann_json
        NexusAssimpImporter
        Threads::Threads
)
if(WIN32)
    target_link_libraries(NexusEditor PRIVATE comdlg32 shell32 bcrypt)
endif()

# The development Editor loads Nexus.ScriptHost directly from the managed build
# output. Keep the native executable and managed ABI in one build transaction so
# an incremental native rebuild cannot start against a stale ScriptHost DLL.
add_dependencies(NexusEditor CompileShaders NexusManaged)

target_compile_definitions(NexusEditor
    PRIVATE
        $<$<CONFIG:Debug>:NEXUS_DEVELOPMENT_ROOT="${CMAKE_SOURCE_DIR}">
        $<$<CONFIG:Debug>:NEXUS_DEVELOPMENT_SHADER_DIR="${SHADER_BINARY_DIR}">
        $<$<CONFIG:Debug>:NEXUS_DEVELOPMENT_DOTNET_ROOT="${NEXUS_DEVELOPMENT_DOTNET_ROOT}">
        $<$<CONFIG:Debug>:NEXUS_DEVELOPMENT_MANAGED_ASSEMBLIES_DIR="${CMAKE_SOURCE_DIR}/managed/Nexus.ScriptHost/bin/$<CONFIG>/net10.0">
        $<$<CONFIG:Debug>:NEXUS_DEVELOPMENT_SCRIPT_COMPILER="${CMAKE_SOURCE_DIR}/tools/Nexus.ScriptCompiler/bin/$<CONFIG>/net10.0/Nexus.ScriptCompiler.exe">
        $<$<CONFIG:Debug>:NEXUS_DEVELOPMENT_PROJECT_FALLBACK=1>
)

set_property(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    PROPERTY VS_STARTUP_PROJECT NexusEditor)
set_property(TARGET NexusEditor
    PROPERTY VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
if(WIN32)
    add_custom_command(TARGET NexusEditor POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${NEXUS_DOTNET_HOST_NATIVE_DIR}/${NEXUS_NETHOST_RUNTIME_FILENAME}"
            "$<TARGET_FILE_DIR:NexusEditor>"
        COMMENT "Deploying nethost next to NexusEditor"
        VERBATIM)
endif()

# Portable Windows distribution. The installed editor resolves all writable
# and read-only runtime paths relative to NexusEditor.exe.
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
    set(NEXUS_PACKAGE_PLATFORM "windows")
    if(NEXUS_DOTNET_HOST_RID STREQUAL "win-arm64")
        set(NEXUS_PACKAGE_ARCHITECTURE "arm64")
    elseif(NEXUS_DOTNET_HOST_RID STREQUAL "win-x86")
        set(NEXUS_PACKAGE_ARCHITECTURE "x86")
    else()
        set(NEXUS_PACKAGE_ARCHITECTURE "x64")
    endif()
    set(NEXUS_DOTNET_EXECUTABLE_FILENAME "dotnet.exe")
    set(NEXUS_CORECLR_FILENAME "coreclr.dll")
    set(NEXUS_HOSTPOLICY_FILENAME "hostpolicy.dll")
    install(FILES
        "${NEXUS_DOTNET_HOST_NATIVE_DIR}/${NEXUS_NETHOST_RUNTIME_FILENAME}"
        DESTINATION "Editors/${PROJECT_VERSION}"
        COMPONENT Editor)
    install(TARGETS NexusHub
        RUNTIME_DEPENDENCIES
            PRE_EXCLUDE_REGEXES
                "api-ms-.*"
                "ext-ms-.*"
            POST_EXCLUDE_REGEXES
                ".*[\\/]system32[\\/].*"
        RUNTIME DESTINATION Hub
        COMPONENT Hub
    )
    install(TARGETS NexusEditor
        RUNTIME_DEPENDENCIES
            PRE_EXCLUDE_REGEXES
                "api-ms-.*"
                "ext-ms-.*"
            POST_EXCLUDE_REGEXES
                ".*[\\/]system32[\\/].*"
        RUNTIME DESTINATION "Editors/${PROJECT_VERSION}"
        COMPONENT Editor
    )
    # The Editor carries only a clean Player runtime template. Project Scenes,
    # ScriptAssemblies and Artifacts are added later by PlayerBuildService.
    set(_nexus_player_template "Editors/${PROJECT_VERSION}/Player")
    install(TARGETS NexusPlayer RUNTIME DESTINATION "${_nexus_player_template}" COMPONENT Editor)
    install(FILES
        "$<TARGET_FILE:glfw>" "$<TARGET_FILE:spdlog::spdlog>" "$<TARGET_FILE:fmt::fmt>"
        "${NEXUS_PLAYER_VULKAN_LOADER}"
        "${NEXUS_DOTNET_HOST_NATIVE_DIR}/${NEXUS_NETHOST_RUNTIME_FILENAME}"
        DESTINATION "${_nexus_player_template}" COMPONENT Editor)
    foreach(_player_shader IN ITEMS
            mesh.vert.spv mesh.frag.spv procedural_sky.vert.spv procedural_sky.frag.spv
            grid.vert.spv grid.frag.spv runtime_ui_rect.vert.spv runtime_ui_rect.frag.spv
            runtime_ui_text.vert.spv runtime_ui_text.frag.spv
            runtime_ui_texture.vert.spv runtime_ui_texture.frag.spv
            shadow_depth.vert.spv hiz_build.comp.spv occlusion_cull.comp.spv
            player_present.vert.spv player_present.frag.spv)
        install(FILES "${SHADER_BINARY_DIR}/${_player_shader}"
            DESTINATION "${_nexus_player_template}/Data/Shaders" COMPONENT Editor)
    endforeach()
    install(FILES "${CMAKE_SOURCE_DIR}/assets/editor/fonts/Inter-Regular.otf"
        DESTINATION "${_nexus_player_template}/Data/Fonts" COMPONENT Editor)
    install(FILES "${CMAKE_SOURCE_DIR}/assets/editor/fonts/Inter-OFL.txt"
        DESTINATION "${_nexus_player_template}/Data/Licenses" COMPONENT Editor)
    install(FILES "${NEXUS_DEVELOPMENT_DOTNET_ROOT}/LICENSE.txt"
        DESTINATION "${_nexus_player_template}/Data/Licenses"
        RENAME "dotnet-LICENSE.txt" COMPONENT Editor)
    install(FILES "${NEXUS_DEVELOPMENT_DOTNET_ROOT}/ThirdPartyNotices.txt"
        DESTINATION "${_nexus_player_template}/Data/Licenses"
        RENAME "dotnet-ThirdPartyNotices.txt" COMPONENT Editor)
    foreach(_player_license IN ITEMS glfw3 spdlog fmt vulkan-loader)
        set(_license_file "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/${_player_license}/copyright")
        install(FILES "${_license_file}"
            DESTINATION "${_nexus_player_template}/Data/Licenses"
            RENAME "${_player_license}.txt" COMPONENT Editor)
    endforeach()
    install(FILES "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/joltphysics/copyright"
        DESTINATION "${_nexus_player_template}/Data/Licenses"
        RENAME "Jolt-MIT.txt" COMPONENT Editor)
else()
    if(APPLE)
        set(NEXUS_PACKAGE_PLATFORM "macos")
    else()
        set(NEXUS_PACKAGE_PLATFORM "linux")
    endif()
    if(NEXUS_DOTNET_HOST_RID MATCHES "arm64$")
        set(NEXUS_PACKAGE_ARCHITECTURE "arm64")
    else()
        set(NEXUS_PACKAGE_ARCHITECTURE "x64")
    endif()
    set(NEXUS_DOTNET_EXECUTABLE_FILENAME "dotnet")
    set(NEXUS_CORECLR_FILENAME "libcoreclr.so")
    set(NEXUS_HOSTPOLICY_FILENAME "libhostpolicy.so")
    install(TARGETS NexusHub RUNTIME DESTINATION Hub COMPONENT Hub)
    install(TARGETS NexusEditor
        RUNTIME DESTINATION "Editors/${PROJECT_VERSION}"
        COMPONENT Editor)
endif()

# The Editor component owns its private CoreCLR and managed toolchain. The Hub
# component deliberately has no install rule for Runtime, Managed, or scripts.
install(FILES
    "${NEXUS_DEVELOPMENT_DOTNET_ROOT}/${NEXUS_DOTNET_EXECUTABLE_FILENAME}"
    DESTINATION "Editors/${PROJECT_VERSION}/Runtime/dotnet"
    COMPONENT Editor)
install(DIRECTORY "${NEXUS_DOTNET_HOSTFXR_SOURCE_DIR}/"
    DESTINATION "Editors/${PROJECT_VERSION}/Runtime/dotnet/host/fxr/${NEXUS_DOTNET_RUNTIME_VERSION}"
    COMPONENT Editor)
install(DIRECTORY "${NEXUS_DOTNET_RUNTIME_SOURCE_DIR}/"
    DESTINATION "Editors/${PROJECT_VERSION}/Runtime/dotnet/shared/Microsoft.NETCore.App/${NEXUS_DOTNET_RUNTIME_VERSION}"
    COMPONENT Editor)
install(FILES
    "${NEXUS_DEVELOPMENT_DOTNET_ROOT}/LICENSE.txt"
    DESTINATION "Editors/${PROJECT_VERSION}/Licenses/Managed"
    RENAME "dotnet-LICENSE.txt"
    COMPONENT Editor)
install(FILES
    "${NEXUS_DEVELOPMENT_DOTNET_ROOT}/ThirdPartyNotices.txt"
    DESTINATION "Editors/${PROJECT_VERSION}/Licenses/Managed"
    RENAME "dotnet-ThirdPartyNotices.txt"
    COMPONENT Editor)
set(NEXUS_JOLT_LICENSE
    "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/joltphysics/copyright")
if(NOT EXISTS "${NEXUS_JOLT_LICENSE}")
    message(FATAL_ERROR "Jolt Physics license notice is missing: ${NEXUS_JOLT_LICENSE}")
endif()
install(FILES "${NEXUS_JOLT_LICENSE}"
    DESTINATION "Editors/${PROJECT_VERSION}/Licenses/Physics"
    RENAME "Jolt-MIT.txt"
    COMPONENT Editor)
install(DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/managed-package/$<CONFIG>/Managed/"
    DESTINATION "Editors/${PROJECT_VERSION}/Managed"
    COMPONENT Editor)
install(DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/managed-package/$<CONFIG>/Tools/Nexus.ScriptCompiler/"
    DESTINATION "Editors/${PROJECT_VERSION}/Tools/Nexus.ScriptCompiler"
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
    OUTPUT_VARIABLE NEXUS_BUILD_COMMIT
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET)
if(NOT NEXUS_BUILD_COMMIT)
    set(NEXUS_BUILD_COMMIT "unknown")
endif()
configure_file(
    "${CMAKE_SOURCE_DIR}/cmake/EditorManifest.json.in"
    "${CMAKE_CURRENT_BINARY_DIR}/EditorManifest.generated.json"
    @ONLY)
file(GENERATE
    OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/EditorManifest.json"
    INPUT "${CMAKE_CURRENT_BINARY_DIR}/EditorManifest.generated.json")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/.nexus-editor-complete"
    "NexusEditor ${PROJECT_VERSION} installation complete\n")
configure_file(
    "${CMAKE_SOURCE_DIR}/cmake/ManagedLicenses.json.in"
    "${CMAKE_CURRENT_BINARY_DIR}/ManagedLicenses.json"
    @ONLY)
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>/EditorManifest.json"
    "${CMAKE_CURRENT_BINARY_DIR}/.nexus-editor-complete"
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
configure_file(
    "${CMAKE_SOURCE_DIR}/packaging/README-Windows.txt"
    "${CMAKE_CURRENT_BINARY_DIR}/README-Windows.txt"
    @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/README-Windows.txt"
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

set(CPACK_GENERATOR "ZIP")
set(CPACK_PACKAGE_NAME "NexusEngine")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY ON)
set(CPACK_ARCHIVE_COMPONENT_INSTALL ON)
set(CPACK_COMPONENTS_GROUPING IGNORE)
set(CPACK_COMPONENTS_ALL Hub Editor)
set(CPACK_ARCHIVE_HUB_FILE_NAME
    "NexusHub-${CPACK_PACKAGE_VERSION}-${NEXUS_PACKAGE_PLATFORM}-${NEXUS_PACKAGE_ARCHITECTURE}")
set(CPACK_ARCHIVE_EDITOR_FILE_NAME
    "NexusEditor-${CPACK_PACKAGE_VERSION}-${NEXUS_PACKAGE_PLATFORM}-${NEXUS_PACKAGE_ARCHITECTURE}")
include(CPack)

configure_file(
    "${CMAKE_SOURCE_DIR}/cmake/BuildEditorDistribution.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/BuildEditorDistribution.cmake"
    @ONLY)
add_custom_target(NexusEditorDistributionPackage
    COMMAND "${CMAKE_COMMAND}" -DNEXUS_CONFIG=$<CONFIG>
        -P "${CMAKE_CURRENT_BINARY_DIR}/BuildEditorDistribution.cmake"
    DEPENDS NexusEditor CompileShaders NexusManagedDistribution
    COMMENT "Building validated Nexus Editor distribution ZIP"
    VERBATIM)

# The project-specific Player output is produced by PlayerBuildService. It is
# never synthesized from the Editor installation or the entire project tree.
set(NEXUS_PLAYER_BUILD_OUTPUT "" CACHE PATH "Validated PlayerBuildService output to package")
set(NEXUS_PLAYER_ZIP_OUTPUT "" CACHE FILEPATH "New portable Player ZIP path")
add_custom_target(VerifyPlayerPackage
    COMMAND "${CMAKE_COMMAND}" -DPLAYER_PACKAGE_DIR=${NEXUS_PLAYER_BUILD_OUTPUT}
        -P "${CMAKE_SOURCE_DIR}/cmake/VerifyPlayerPackage.cmake"
    COMMENT "Verifying an explicitly selected Player build output"
    VERBATIM)
add_custom_target(NexusPlayerDistributionPackage
    COMMAND "${CMAKE_COMMAND}" -DPLAYER_PACKAGE_DIR=${NEXUS_PLAYER_BUILD_OUTPUT}
        -DPLAYER_ZIP_OUTPUT=${NEXUS_PLAYER_ZIP_OUTPUT}
        -P "${CMAKE_SOURCE_DIR}/cmake/BuildPlayerDistribution.cmake"
    COMMENT "Packaging verified PlayerBuildService output as a portable ZIP"
    VERBATIM)

if(BUILD_TESTING)
    add_executable(NexusUITextLayoutTests
        tests/runtime/UITextLayoutTests.cpp
        src/runtime/ui/RuntimeFont.cpp
        src/runtime/ui/UITextLayout.cpp
        src/scene/GameObjectId.cpp)
    target_include_directories(NexusUITextLayoutTests PRIVATE src ${STB_INCLUDE_DIR})
    target_compile_definitions(NexusUITextLayoutTests PRIVATE
        NEXUS_TEST_FONT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/assets/editor/fonts")
    add_test(NAME NexusUITextLayoutTests COMMAND NexusUITextLayoutTests)

    add_executable(NexusRuntimeFontTests
        tests/runtime/RuntimeFontTests.cpp
        src/runtime/ui/RuntimeFont.cpp)
    target_include_directories(NexusRuntimeFontTests PRIVATE src ${STB_INCLUDE_DIR})
    target_compile_definitions(NexusRuntimeFontTests PRIVATE
        NEXUS_TEST_FONT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/assets/editor/fonts")
    add_test(NAME NexusRuntimeFontTests COMMAND NexusRuntimeFontTests)

    add_executable(NexusRuntimeUIDrawCommandTests
        tests/runtime/RuntimeUIDrawCommandTests.cpp
        src/scene/GameObjectId.cpp
        src/runtime/ui/UIDrawCommand.cpp
        src/runtime/ui/RuntimeFont.cpp
        src/runtime/ui/UITextLayout.cpp
        src/rhi/vulkan/ui/RuntimeUIRenderPass.cpp
        src/VulkanBufferUtils.cpp)
    target_include_directories(NexusRuntimeUIDrawCommandTests PRIVATE src ${STB_INCLUDE_DIR})
    target_link_libraries(NexusRuntimeUIDrawCommandTests PRIVATE Vulkan::Vulkan)
    add_test(NAME NexusRuntimeUIDrawCommandTests
        COMMAND NexusRuntimeUIDrawCommandTests)

    add_executable(NexusUIHitTesterTests
        tests/runtime/UIHitTesterTests.cpp
        src/scene/GameObjectId.cpp
        src/runtime/ui/UIHitTester.cpp
        src/runtime/ui/UIDrawCommand.cpp
        src/runtime/ui/UIRuntimeLayoutSystem.cpp
        src/input/InputRouter.cpp
        src/input/InputDeviceState.cpp)
    target_include_directories(NexusUIHitTesterTests PRIVATE src)
    add_test(NAME NexusUIHitTesterTests COMMAND NexusUIHitTesterTests)

    add_executable(NexusRuntimeUIPointerEventTests
        tests/runtime/RuntimeUIPointerEventTests.cpp
        src/scene/GameObjectId.cpp
        src/runtime/ui/RuntimeUIPointerEventSystem.cpp
        src/runtime/ui/UIHitTester.cpp
        src/input/InputRouter.cpp
        src/input/InputDeviceState.cpp)
    target_include_directories(NexusRuntimeUIPointerEventTests PRIVATE src)
    add_test(NAME NexusRuntimeUIPointerEventTests
        COMMAND NexusRuntimeUIPointerEventTests)

    add_executable(NexusRuntimeUIKeyboardEventTests
        tests/runtime/RuntimeUIKeyboardEventTests.cpp
        src/scene/GameObjectId.cpp
        src/runtime/ui/RuntimeUIKeyboardEventSystem.cpp
        src/input/InputActionRuntime.cpp
        src/input/InputActionSnapshot.cpp
        src/input/InputRouter.cpp
        src/input/InputDeviceState.cpp)
    target_include_directories(NexusRuntimeUIKeyboardEventTests PRIVATE src)
    add_test(NAME NexusRuntimeUIKeyboardEventTests
        COMMAND NexusRuntimeUIKeyboardEventTests)

    add_executable(NexusUIRuntimeLayoutSystemTests
        tests/runtime/UIRuntimeLayoutSystemTests.cpp
        src/scene/GameObjectId.cpp
        src/runtime/ui/UIRuntimeLayoutSystem.cpp
        src/runtime/ui/UIDrawCommand.cpp)
    target_include_directories(NexusUIRuntimeLayoutSystemTests PRIVATE src)
    add_test(NAME NexusUIRuntimeLayoutSystemTests
        COMMAND NexusUIRuntimeLayoutSystemTests)

    add_executable(NexusRuntimeUiFoundationTests
        tests/runtime/RuntimeUiFoundationTests.cpp
        src/scene/GameObjectId.cpp
        src/runtime/ui/RuntimeUiTypes.cpp
        src/runtime/ui/RuntimeUiSession.cpp)
    target_include_directories(NexusRuntimeUiFoundationTests PRIVATE src)
    add_test(NAME NexusRuntimeUiFoundationTests
        COMMAND NexusRuntimeUiFoundationTests)

    add_executable(NexusInputFoundationTests
        tests/input/InputFoundationTests.cpp
        ${NEXUS_INPUT_SOURCES})
    target_include_directories(NexusInputFoundationTests PRIVATE src)
    target_link_libraries(NexusInputFoundationTests PRIVATE glfw)
    add_test(NAME NexusInputFoundationTests COMMAND NexusInputFoundationTests)
    set_tests_properties(NexusInputFoundationTests PROPERTIES SKIP_RETURN_CODE 77)

    add_executable(NexusInputActionTests
        tests/input/InputActionTests.cpp
        ${NEXUS_INPUT_SOURCES})
    target_include_directories(NexusInputActionTests PRIVATE src)
    target_link_libraries(NexusInputActionTests PRIVATE glfw)
    add_test(NAME NexusInputActionTests COMMAND NexusInputActionTests)

    add_executable(NexusInputActionAssetTests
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
    target_include_directories(NexusInputActionAssetTests PRIVATE src)
    target_link_libraries(NexusInputActionAssetTests PRIVATE
        nlohmann_json::nlohmann_json glm::glm)
    add_test(NAME NexusInputActionAssetTests COMMAND NexusInputActionAssetTests)

    add_executable(NexusInputActionsEditorModelTests
        tests/editor/InputActionsEditorModelTests.cpp
        src/core/ProjectContext.cpp
        src/assets/AssetUuid.cpp
        src/assets/input/InputActionAssetSerializer.cpp
        src/input/InputDeviceState.cpp
        src/input/InputActionRuntime.cpp
        src/editor/InputActionsEditorModel.cpp)
    target_include_directories(NexusInputActionsEditorModelTests PRIVATE src)
    target_link_libraries(NexusInputActionsEditorModelTests PRIVATE
        nlohmann_json::nlohmann_json glm::glm)
    add_test(NAME NexusInputActionsEditorModelTests
        COMMAND NexusInputActionsEditorModelTests)

    add_test(NAME NexusEditorStartupBindingOrderTests
        COMMAND ${CMAKE_COMMAND} -DSOURCE_ROOT=${CMAKE_SOURCE_DIR}
            -P ${CMAKE_SOURCE_DIR}/tests/editor/VerifyEditorStartupBindingOrder.cmake)
    add_executable(NexusEditorStartupValidatorTests
        tests/core/EditorStartupValidatorTests.cpp
        src/core/EditorStartupValidator.cpp
        src/core/EditorRuntimeContext.cpp
        src/hub/EditorManifest.cpp
        src/hub/EditorInstallation.cpp)
    target_link_libraries(NexusEditorStartupValidatorTests PRIVATE
        nlohmann_json::nlohmann_json)
    add_test(NAME NexusEditorStartupValidatorTests
        COMMAND NexusEditorStartupValidatorTests)

    add_executable(NexusBuildVersionTests tests/core/BuildVersionTests.cpp)
    add_test(NAME NexusBuildVersionTests COMMAND NexusBuildVersionTests)

    add_executable(NexusEditorInstallationTests
        tests/hub/EditorInstallationTests.cpp
        src/hub/EditorInstallation.cpp)
    add_test(NAME NexusEditorInstallationTests
        COMMAND NexusEditorInstallationTests)

    add_executable(NexusEditorInstallationRegistryTests
        tests/hub/EditorInstallationRegistryTests.cpp
        src/hub/EditorInstallation.cpp
        src/hub/EditorInstallationRegistry.cpp
        src/core/EditorUserDataContext.cpp
        src/core/HubUserDataContext.cpp
        src/core/EditorRuntimeContext.cpp
        src/core/ProjectContext.cpp)
    target_link_libraries(NexusEditorInstallationRegistryTests PRIVATE
        nlohmann_json::nlohmann_json)
    add_test(NAME NexusEditorInstallationRegistryTests
        COMMAND NexusEditorInstallationRegistryTests)

    add_executable(NexusEditorInstallationScannerTests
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
    target_link_libraries(NexusEditorInstallationScannerTests PRIVATE
        nlohmann_json::nlohmann_json)
    add_test(NAME NexusEditorInstallationScannerTests
        COMMAND NexusEditorInstallationScannerTests)

    add_executable(NexusEditorManifestTests
        tests/hub/EditorManifestTests.cpp
        src/hub/EditorManifest.cpp
        src/hub/EditorInstallation.cpp)
    target_link_libraries(NexusEditorManifestTests PRIVATE
        nlohmann_json::nlohmann_json)
    add_test(NAME NexusEditorManifestTests COMMAND NexusEditorManifestTests)

    add_executable(NexusEditorVersionResolverTests
        tests/hub/EditorVersionResolverTests.cpp
        src/hub/EditorVersionResolver.cpp
        src/hub/EditorInstallation.cpp
        src/hub/EditorInstallationRegistry.cpp
        src/core/HubUserDataContext.cpp
        src/core/EditorRuntimeContext.cpp
        src/core/ProjectContext.cpp)
    target_link_libraries(NexusEditorVersionResolverTests PRIVATE
        nlohmann_json::nlohmann_json)
    add_test(NAME NexusEditorVersionResolverTests
        COMMAND NexusEditorVersionResolverTests)

    add_executable(NexusEditorUninstallServiceTests
        tests/hub/EditorUninstallServiceTests.cpp
        src/hub/EditorUninstallService.cpp)
    add_test(NAME NexusEditorUninstallServiceTests
        COMMAND NexusEditorUninstallServiceTests)

    add_executable(NexusEditorDistributionPackageTests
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
    target_link_libraries(NexusEditorDistributionPackageTests PRIVATE
        nlohmann_json::nlohmann_json
        $<IF:$<TARGET_EXISTS:MINIZIP::minizip>,MINIZIP::minizip,MINIZIP::minizipstatic>
        bcrypt)
    add_test(NAME NexusEditorDistributionPackageTests
        COMMAND NexusEditorDistributionPackageTests)

    add_executable(NexusHubThemeTests
        tests/hub/HubThemeTests.cpp
        src/hub/HubTheme.cpp)
    target_link_libraries(NexusHubThemeTests PRIVATE imgui::imgui)
    add_test(NAME NexusHubThemeTests COMMAND NexusHubThemeTests)

    if(WIN32)
        add_executable(NexusHubWindowChromeTests tests/hub/HubWindowChromeTests.cpp
            src/hub/HubWindowChrome.cpp src/hub/HubTheme.cpp)
        target_include_directories(NexusHubWindowChromeTests PRIVATE src)
        target_link_libraries(NexusHubWindowChromeTests PRIVATE imgui::imgui dwmapi)
        add_test(NAME NexusHubWindowChromeTests COMMAND NexusHubWindowChromeTests)
        set_tests_properties(NexusHubWindowChromeTests PROPERTIES SKIP_RETURN_CODE 77)
    endif()

    add_executable(NexusHubWidgetTests
        tests/hub/HubWidgetTests.cpp
        src/hub/HubTheme.cpp
        src/hub/HubWidgets.cpp
        src/hub/HubProjectCard.cpp
        src/hub/HubCreateProjectForm.cpp
        src/hub/HubInstallsPage.cpp
        src/hub/HubSettingsPage.cpp
        src/hub/HubLocalization.cpp)
    target_link_libraries(NexusHubWidgetTests PRIVATE imgui::imgui)
    target_compile_definitions(NexusHubWidgetTests PRIVATE NEXUS_TEST_SOURCE_ROOT="${CMAKE_SOURCE_DIR}")
    add_test(NAME NexusHubWidgetTests COMMAND NexusHubWidgetTests)

    add_executable(NexusHubNavigationTests
        tests/hub/HubNavigationTests.cpp
        src/hub/HubTheme.cpp
        src/hub/HubLocalization.cpp)
    target_link_libraries(NexusHubNavigationTests PRIVATE imgui::imgui)
    add_test(NAME NexusHubNavigationTests COMMAND NexusHubNavigationTests)

    add_executable(NexusHubLocalizationTests
        tests/hub/HubLocalizationTests.cpp
        src/hub/HubLocalization.cpp)
    add_test(NAME NexusHubLocalizationTests COMMAND NexusHubLocalizationTests)

    add_executable(NexusHubRuntimeContextTests
        tests/hub/HubRuntimeContextTests.cpp
        src/hub/HubRuntimeContext.cpp
        src/hub/EditorInstallation.cpp
        src/hub/ProjectTemplateCatalog.cpp
        src/core/EditorRuntimeContext.cpp
        src/core/EditorUserDataContext.cpp
        src/core/HubUserDataContext.cpp)
    target_link_libraries(NexusHubRuntimeContextTests PRIVATE
        nlohmann_json::nlohmann_json)
    add_test(NAME NexusHubRuntimeContextTests
        COMMAND NexusHubRuntimeContextTests)

    add_executable(NexusHubApplicationTests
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
    target_link_libraries(NexusHubApplicationTests PRIVATE
        spdlog::spdlog
        nlohmann_json::nlohmann_json
        $<IF:$<TARGET_EXISTS:MINIZIP::minizip>,MINIZIP::minizip,MINIZIP::minizipstatic>
        bcrypt)
    add_test(NAME NexusHubApplicationTests
        COMMAND NexusHubApplicationTests)

    add_executable(NexusEditorLaunchServiceTests
        tests/hub/EditorLaunchServiceTests.cpp
        src/hub/EditorLaunchService.cpp
        src/hub/EditorInstallation.cpp
        src/core/ProjectContext.cpp)
    add_test(NAME NexusEditorLaunchServiceTests
        COMMAND NexusEditorLaunchServiceTests)

    add_executable(NexusHubTaskQueueTests
        tests/hub/HubTaskQueueTests.cpp
        src/hub/HubTaskQueue.cpp)
    add_test(NAME NexusHubTaskQueueTests COMMAND NexusHubTaskQueueTests)

    add_executable(NexusHubErrorPresenterTests
        tests/hub/HubErrorPresenterTests.cpp
        src/hub/HubErrorPresenter.cpp
        src/hub/EditorLaunchService.cpp
        src/hub/EditorInstallation.cpp
        src/core/ProjectLoader.cpp
        src/core/ProjectDescriptor.cpp
        src/core/ProjectContext.cpp
        src/core/Log.cpp)
    target_link_libraries(NexusHubErrorPresenterTests PRIVATE
        nlohmann_json::nlohmann_json
        spdlog::spdlog)
    add_test(NAME NexusHubErrorPresenterTests COMMAND NexusHubErrorPresenterTests)

    add_executable(NexusHubPlatformShellTests
        tests/hub/HubPlatformShellTests.cpp
        src/hub/HubPlatformShell.cpp)
    add_test(NAME NexusHubPlatformShellTests
        COMMAND NexusHubPlatformShellTests)

    add_executable(NexusOpenExistingProjectJobTests
        tests/hub/OpenExistingProjectJobTests.cpp
        src/hub/OpenExistingProjectJob.cpp
        src/core/Log.cpp
        src/core/ProjectLoader.cpp
        src/core/ProjectDescriptor.cpp
        src/core/ProjectContext.cpp)
    target_link_libraries(NexusOpenExistingProjectJobTests PRIVATE
        nlohmann_json::nlohmann_json
        spdlog::spdlog)
    add_test(NAME NexusOpenExistingProjectJobTests
        COMMAND NexusOpenExistingProjectJobTests)

    add_executable(NexusProjectTemplateCatalogTests
        tests/hub/ProjectTemplateCatalogTests.cpp
        src/hub/ProjectTemplateCatalog.cpp)
    target_link_libraries(NexusProjectTemplateCatalogTests PRIVATE
        nlohmann_json::nlohmann_json)
    add_test(NAME NexusProjectTemplateCatalogTests
        COMMAND NexusProjectTemplateCatalogTests)

    add_executable(NexusHubProjectCreationJobTests
        tests/hub/ProjectCreationJobTests.cpp
        src/hub/ProjectCreationJob.cpp
        src/core/Log.cpp
        src/core/ProjectCreationService.cpp
        src/core/ProjectLoader.cpp
        src/core/ProjectDescriptor.cpp
        src/core/ProjectContext.cpp)
    target_link_libraries(NexusHubProjectCreationJobTests PRIVATE
        nlohmann_json::nlohmann_json
        spdlog::spdlog)
    add_test(NAME NexusHubProjectCreationJobTests
        COMMAND NexusHubProjectCreationJobTests)

    add_executable(NexusHubProjectViewModelTests
        tests/hub/HubProjectViewModelTests.cpp
        src/hub/HubProjectViewModel.cpp)
    add_test(NAME NexusHubProjectViewModelTests
        COMMAND NexusHubProjectViewModelTests)

    add_executable(NexusHubProjectControllerTests
        tests/hub/HubProjectControllerTests.cpp
        src/hub/HubProjectController.cpp
        src/hub/HubProjectViewModel.cpp
        src/hub/ProjectValidationJob.cpp
        src/core/Log.cpp
        src/core/ProjectLoader.cpp
        src/core/ProjectContext.cpp
        src/core/RecentProjectsStore.cpp
        src/core/ProjectDescriptor.cpp)
    target_link_libraries(NexusHubProjectControllerTests PRIVATE
        nlohmann_json::nlohmann_json
        spdlog::spdlog)
    add_test(NAME NexusHubProjectControllerTests
        COMMAND NexusHubProjectControllerTests)

    add_executable(NexusHubEndToEndTests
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
    target_link_libraries(NexusHubEndToEndTests PRIVATE
        nlohmann_json::nlohmann_json
        spdlog::spdlog)
    add_test(NAME NexusHubEndToEndTests COMMAND NexusHubEndToEndTests)

    add_executable(NexusHubMultiEditorIsolationTests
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
    target_link_libraries(NexusHubMultiEditorIsolationTests PRIVATE
        nlohmann_json::nlohmann_json spdlog::spdlog)
    add_test(NAME NexusHubMultiEditorIsolationTests
        COMMAND NexusHubMultiEditorIsolationTests)

    add_executable(NexusFormalInstallationLayoutEndToEndTests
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
    target_link_libraries(NexusFormalInstallationLayoutEndToEndTests PRIVATE
        nlohmann_json::nlohmann_json spdlog::spdlog)
    add_test(NAME NexusFormalInstallationLayoutEndToEndTests
        COMMAND NexusFormalInstallationLayoutEndToEndTests)

    add_executable(NexusProjectValidationJobTests
        tests/hub/ProjectValidationJobTests.cpp
        src/hub/ProjectValidationJob.cpp
        src/core/Log.cpp
        src/core/ProjectContext.cpp
        src/core/ProjectDescriptor.cpp
        src/core/ProjectLoader.cpp)
    target_link_libraries(NexusProjectValidationJobTests PRIVATE
        nlohmann_json::nlohmann_json
        spdlog::spdlog)
    add_test(NAME NexusProjectValidationJobTests
        COMMAND NexusProjectValidationJobTests)

    add_executable(NexusRuntimeContextTests
        tests/core/RuntimeContextTests.cpp
        src/core/EditorRuntimeContext.cpp
        src/core/ProjectContext.cpp)
    add_test(NAME NexusRuntimeContextTests COMMAND NexusRuntimeContextTests)

    add_executable(NexusPlatformShellTests
        tests/core/PlatformShellTests.cpp
        src/core/PlatformShell.cpp)
    if(WIN32)
        target_link_libraries(NexusPlatformShellTests PRIVATE shell32)
    endif()
    add_test(NAME NexusPlatformShellTests COMMAND NexusPlatformShellTests)

    add_executable(NexusDotNetHostTests
        tests/runtime/DotNetHostTests.cpp)
    target_link_libraries(NexusDotNetHostTests PRIVATE NexusDotNetHost)
    if(WIN32)
        add_custom_command(TARGET NexusDotNetHostTests POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${NEXUS_DOTNET_HOST_NATIVE_DIR}/${NEXUS_NETHOST_RUNTIME_FILENAME}"
                "$<TARGET_FILE_DIR:NexusDotNetHostTests>"
            COMMENT "Deploying nethost next to NexusDotNetHostTests"
            VERBATIM)
    endif()
    target_compile_definitions(NexusDotNetHostTests PRIVATE
        NEXUS_TEST_EDITOR_EXECUTABLE="$<TARGET_FILE:NexusEditor>"
        NEXUS_TEST_DOTNET_ROOT="${NEXUS_DEVELOPMENT_DOTNET_ROOT}"
        NEXUS_TEST_HOSTFXR_PATH="${NEXUS_DEVELOPMENT_HOSTFXR_PATH}"
        NEXUS_TEST_MANAGED_ROOT="${CMAKE_SOURCE_DIR}/managed/Nexus.ScriptHost/bin/$<CONFIG>/net10.0"
        NEXUS_TEST_SCRIPT_ASSEMBLY="${CMAKE_SOURCE_DIR}/managed/Nexus.ScriptTests/bin/$<CONFIG>/net10.0/Nexus.ScriptTests.dll")
    target_link_libraries(NexusDotNetHostTests PRIVATE glm::glm)
    add_test(NAME NexusManagedRuntimeFixture
        COMMAND "${CMAKE_COMMAND}" --build "${CMAKE_BINARY_DIR}"
            --config "$<IF:$<BOOL:$<CONFIG>>,$<CONFIG>,Debug>"
            --target NexusManaged)
    set_tests_properties(NexusManagedRuntimeFixture PROPERTIES
        FIXTURES_SETUP NexusManagedRuntime)
    add_test(NAME NexusDotNetHostTests COMMAND NexusDotNetHostTests)
    set_tests_properties(NexusDotNetHostTests PROPERTIES
        FIXTURES_REQUIRED NexusManagedRuntime)
    add_test(NAME NexusDotNetHostAbiMismatchTests
        COMMAND NexusDotNetHostTests --abi-mismatch)
    set_tests_properties(NexusDotNetHostAbiMismatchTests PROPERTIES
        FIXTURES_REQUIRED NexusManagedRuntime)

    add_executable(NexusNativeManagedBridgeAbiTests
        tests/runtime/NativeManagedBridgeAbiTests.cpp)
    target_link_libraries(NexusNativeManagedBridgeAbiTests
        PRIVATE NexusDotNetHost)
    add_test(NAME NexusNativeManagedBridgeAbiTests
        COMMAND NexusNativeManagedBridgeAbiTests)

    add_executable(NexusProjectLoaderTests
        tests/core/ProjectLoaderTests.cpp
        src/core/Log.cpp
        src/core/ProjectContext.cpp
        src/core/ProjectDescriptor.cpp
        src/core/ProjectLoader.cpp)
    target_link_libraries(NexusProjectLoaderTests
        PRIVATE nlohmann_json::nlohmann_json spdlog::spdlog)
    add_test(NAME NexusProjectLoaderTests COMMAND NexusProjectLoaderTests)

    add_executable(NexusProjectCreationServiceTests
        tests/core/ProjectCreationServiceTests.cpp
        src/core/Log.cpp
        src/core/ProjectContext.cpp
        src/core/ProjectDescriptor.cpp
        src/core/ProjectLoader.cpp
        src/core/ProjectCreationService.cpp)
    target_link_libraries(NexusProjectCreationServiceTests
        PRIVATE nlohmann_json::nlohmann_json spdlog::spdlog)
    add_test(NAME NexusProjectCreationServiceTests
        COMMAND NexusProjectCreationServiceTests)

    add_executable(NexusEditorCommandLineTests
        tests/core/EditorCommandLineTests.cpp
        src/core/EditorCommandLine.cpp)
    add_test(NAME NexusEditorCommandLineTests
        COMMAND NexusEditorCommandLineTests)

    add_executable(NexusEditorStartupProgressTests tests/hub/EditorStartupProgressTests.cpp src/core/EditorStartupProgress.cpp)
    target_link_libraries(NexusEditorStartupProgressTests PRIVATE nlohmann_json::nlohmann_json)
    add_test(NAME NexusEditorStartupProgressTests COMMAND NexusEditorStartupProgressTests)
    add_executable(NexusHubStartupWindowTests tests/hub/HubStartupWindowTests.cpp src/hub/HubStartupWindow.cpp src/hub/HubTheme.cpp)
    target_link_libraries(NexusHubStartupWindowTests PRIVATE imgui::imgui)
    target_compile_definitions(NexusHubStartupWindowTests PRIVATE NEXUS_TEST_SOURCE_ROOT="${CMAKE_SOURCE_DIR}")
    if(WIN32)
        target_link_libraries(NexusHubStartupWindowTests PRIVATE gdiplus)
    endif()
    add_test(NAME NexusHubStartupWindowTests COMMAND NexusHubStartupWindowTests)

    add_executable(NexusEditorStartupProjectSelectorTests
        tests/core/EditorStartupProjectSelectorTests.cpp
        src/core/Log.cpp
        src/core/ProjectContext.cpp
        src/core/ProjectDescriptor.cpp
        src/core/ProjectLoader.cpp
        src/core/EditorStartupProjectSelector.cpp)
    target_link_libraries(NexusEditorStartupProjectSelectorTests
        PRIVATE nlohmann_json::nlohmann_json spdlog::spdlog)
    add_test(NAME NexusEditorStartupProjectSelectorTests
        COMMAND NexusEditorStartupProjectSelectorTests)

    add_executable(NexusEditorUserDataContextTests
        tests/core/EditorUserDataContextTests.cpp
        src/core/EditorRuntimeContext.cpp
        src/core/ProjectContext.cpp
        src/core/EditorUserDataContext.cpp)
    add_test(NAME NexusEditorUserDataContextTests
        COMMAND NexusEditorUserDataContextTests)

    add_executable(NexusHubUserDataContextTests
        tests/core/HubUserDataContextTests.cpp
        src/core/HubUserDataContext.cpp)
    add_test(NAME NexusHubUserDataContextTests
        COMMAND NexusHubUserDataContextTests)

    add_executable(NexusRecentProjectsStoreTests
        tests/core/RecentProjectsStoreTests.cpp
        src/core/Log.cpp
        src/core/ProjectContext.cpp
        src/core/ProjectDescriptor.cpp
        src/core/ProjectLoader.cpp
        src/core/RecentProjectsStore.cpp)
    target_link_libraries(NexusRecentProjectsStoreTests
        PRIVATE nlohmann_json::nlohmann_json spdlog::spdlog)
    add_test(NAME NexusRecentProjectsStoreTests
        COMMAND NexusRecentProjectsStoreTests)

    add_executable(NexusProjectIsolationTests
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
    target_sources(NexusProjectIsolationTests PRIVATE
        src/assets/prefab/PrefabAssetIdentity.cpp
        src/assets/input/InputActionAssetIdentity.cpp)
    target_include_directories(NexusProjectIsolationTests PRIVATE src)
    target_link_libraries(NexusProjectIsolationTests PRIVATE
        nlohmann_json::nlohmann_json glm::glm spdlog::spdlog)
    add_test(NAME NexusProjectIsolationTests
        COMMAND NexusProjectIsolationTests)

    add_executable(NexusProjectSettingsServiceTests
        tests/core/ProjectSettingsServiceTests.cpp
        src/core/ProjectContext.cpp
        src/core/ProjectSettingsService.cpp)
    target_include_directories(NexusProjectSettingsServiceTests PRIVATE src)
    target_link_libraries(NexusProjectSettingsServiceTests PRIVATE
        nlohmann_json::nlohmann_json)
    add_test(NAME NexusProjectSettingsServiceTests
        COMMAND NexusProjectSettingsServiceTests)

    add_executable(NexusBuildSettingsServiceTests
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
    target_include_directories(NexusBuildSettingsServiceTests PRIVATE src)
    target_link_libraries(NexusBuildSettingsServiceTests PRIVATE
        nlohmann_json::nlohmann_json glm::glm)
    add_test(NAME NexusBuildSettingsServiceTests COMMAND NexusBuildSettingsServiceTests)

    add_executable(NexusBuildSettingsWindowTests
        tests/editor/BuildSettingsWindowTests.cpp
        src/editor/BuildSettingsWindowModel.cpp
        src/core/BuildSettingsService.cpp
        src/core/ProjectContext.cpp
        src/assets/AssetUuid.cpp
        src/assets/registry/AssetRegistryEntry.cpp
        src/assets/registry/AssetRegistry.cpp)
    target_include_directories(NexusBuildSettingsWindowTests PRIVATE src)
    target_link_libraries(NexusBuildSettingsWindowTests PRIVATE nlohmann_json::nlohmann_json)
    add_test(NAME NexusBuildSettingsWindowTests COMMAND NexusBuildSettingsWindowTests)

    add_executable(NexusPlayerBuildPreflightTests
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
    target_include_directories(NexusPlayerBuildPreflightTests PRIVATE src)
    target_link_libraries(NexusPlayerBuildPreflightTests PRIVATE nlohmann_json::nlohmann_json glm::glm)
    if(WIN32)
        target_link_libraries(NexusPlayerBuildPreflightTests PRIVATE bcrypt)
    endif()
    add_test(NAME NexusPlayerBuildPreflightTests COMMAND NexusPlayerBuildPreflightTests)

    add_executable(NexusRuntimeServiceBoundaryTests
        tests/runtime/RuntimeServiceBoundaryTests.cpp
        src/core/ProjectContext.cpp
        src/input/InputRouter.cpp
        src/input/InputDeviceState.cpp)
    target_include_directories(NexusRuntimeServiceBoundaryTests PRIVATE src ${Vulkan_INCLUDE_DIRS})
    target_link_libraries(NexusRuntimeServiceBoundaryTests PRIVATE NexusRuntimeHostServices glm::glm)
    target_compile_definitions(NexusRuntimeServiceBoundaryTests PRIVATE NEXUS_SOURCE_ROOT="${CMAKE_SOURCE_DIR}")
    add_test(NAME NexusRuntimeServiceBoundaryTests COMMAND NexusRuntimeServiceBoundaryTests)

    add_executable(NexusProjectStartupEndToEndTests
        tests/core/ProjectStartupEndToEndTests.cpp
        src/core/Log.cpp
        src/core/EditorCommandLine.cpp
        src/core/EditorStartupProjectSelector.cpp
        src/core/ProjectContext.cpp
        src/core/ProjectDescriptor.cpp
        src/core/ProjectLoader.cpp
        src/core/RecentProjectsStore.cpp)
    target_include_directories(NexusProjectStartupEndToEndTests PRIVATE src)
    target_link_libraries(NexusProjectStartupEndToEndTests PRIVATE
        nlohmann_json::nlohmann_json spdlog::spdlog)
    add_test(NAME NexusProjectStartupEndToEndTests
        COMMAND NexusProjectStartupEndToEndTests)

    add_executable(NexusGameObjectTests
        tests/scene/GameObjectTests.cpp
        src/scene/GameObjectId.cpp
        src/scene/GameObject.cpp
    )
    add_test(NAME NexusGameObjectTests COMMAND NexusGameObjectTests)

    add_executable(NexusTransformHierarchyTests
        tests/scene/TransformHierarchyTests.cpp
        src/scene/GameObjectId.cpp
        src/scene/GameObject.cpp
        src/scene/Transform.cpp
        src/scene/TransformComponent.cpp
        src/scene/GameObjectHierarchy.cpp
    )
    target_link_libraries(NexusTransformHierarchyTests PRIVATE glm::glm)
    add_test(
        NAME NexusTransformHierarchyTests
        COMMAND NexusTransformHierarchyTests)

    add_executable(NexusGameObjectContainerTests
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
    target_link_libraries(NexusGameObjectContainerTests PRIVATE glm::glm)
    add_test(
        NAME NexusGameObjectContainerTests
        COMMAND NexusGameObjectContainerTests)

    add_executable(NexusGameObjectSubtreeSnapshotCloneTests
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
        NexusGameObjectSubtreeSnapshotCloneTests PRIVATE src)
    target_link_libraries(
        NexusGameObjectSubtreeSnapshotCloneTests PRIVATE glm::glm)
    add_test(
        NAME NexusGameObjectSubtreeSnapshotCloneTests
        COMMAND NexusGameObjectSubtreeSnapshotCloneTests)

    add_executable(NexusEditorSelectionTests
        tests/editor/EditorSelectionTests.cpp
        src/editor/EditorSelection.cpp
        src/scene/GameObjectId.cpp
    )
    add_test(
        NAME NexusEditorSelectionTests
        COMMAND NexusEditorSelectionTests)

    add_executable(NexusHierarchyInteractionTests
        tests/editor/HierarchyInteractionTests.cpp
        src/editor/EditorSelection.cpp src/scene/GameObjectId.cpp)
    target_include_directories(NexusHierarchyInteractionTests PRIVATE src)
    add_test(NAME NexusHierarchyInteractionTests COMMAND NexusHierarchyInteractionTests)

    add_executable(NexusEditorProjectLifecycleTests
        tests/editor/EditorProjectLifecycleTests.cpp
        src/editor/EditorProjectLifecycle.cpp
        src/core/Log.cpp
        src/core/ProjectContext.cpp
        src/core/ProjectDescriptor.cpp
        src/core/ProjectLoader.cpp)
    target_include_directories(
        NexusEditorProjectLifecycleTests PRIVATE src)
    target_link_libraries(NexusEditorProjectLifecycleTests PRIVATE
        nlohmann_json::nlohmann_json spdlog::spdlog)
    add_test(NAME NexusEditorProjectLifecycleTests
        COMMAND NexusEditorProjectLifecycleTests)

    add_executable(NexusEditorInspectorModelTests
        tests/editor/EditorInspectorModelTests.cpp
        src/editor/EditorInspectorModel.cpp
        src/scene/CameraComponent.cpp
        src/scene/DirectionalLightComponent.cpp
    )
    target_include_directories(
        NexusEditorInspectorModelTests PRIVATE src)
    target_link_libraries(
        NexusEditorInspectorModelTests PRIVATE glm::glm)
    add_test(
        NAME NexusEditorInspectorModelTests
        COMMAND NexusEditorInspectorModelTests)

    add_executable(NexusComponentPropertyTests
        tests/scene/ComponentPropertyTests.cpp
        src/scene/ComponentProperty.cpp)
    target_include_directories(NexusComponentPropertyTests PRIVATE src)
    target_link_libraries(NexusComponentPropertyTests PRIVATE glm::glm)
    add_test(NAME NexusComponentPropertyTests
        COMMAND NexusComponentPropertyTests)

    add_executable(NexusEditorTransformEditTransactionTests
        tests/editor/EditorTransformEditTransactionTests.cpp
        src/editor/EditorTransformEditTransaction.cpp
        src/scene/GameObjectId.cpp
        src/scene/Transform.cpp
    )
    target_include_directories(
        NexusEditorTransformEditTransactionTests PRIVATE src)
    target_link_libraries(
        NexusEditorTransformEditTransactionTests PRIVATE glm::glm)
    add_test(
        NAME NexusEditorTransformEditTransactionTests
        COMMAND NexusEditorTransformEditTransactionTests)

    add_executable(NexusEditorCommandStackTests
        tests/editor/EditorCommandStackTests.cpp
        src/editor/EditorCommandStack.cpp
        src/editor/EditorTransaction.cpp
    )
    target_include_directories(
        NexusEditorCommandStackTests PRIVATE src)
    add_test(
        NAME NexusEditorCommandStackTests
        COMMAND NexusEditorCommandStackTests)

    add_executable(NexusTransformInspectorCommandTests
        tests/editor/TransformInspectorCommandTests.cpp
        src/editor/EditorCommandStack.cpp
        src/editor/EditorTransaction.cpp
        src/editor/TransformCommand.cpp
        src/scene/GameObjectId.cpp
        src/scene/Transform.cpp
    )
    target_include_directories(
        NexusTransformInspectorCommandTests PRIVATE src)
    target_link_libraries(
        NexusTransformInspectorCommandTests PRIVATE glm::glm)
    add_test(
        NAME NexusTransformInspectorCommandTests
        COMMAND NexusTransformInspectorCommandTests)

    add_executable(NexusGameObjectPropertyCommandTests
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
        NexusGameObjectPropertyCommandTests PRIVATE src)
    target_link_libraries(
        NexusGameObjectPropertyCommandTests PRIVATE glm::glm)
    add_test(
        NAME NexusGameObjectPropertyCommandTests
        COMMAND NexusGameObjectPropertyCommandTests)

    add_executable(NexusCreateGameObjectCommandTests
        tests/editor/CreateGameObjectCommandTests.cpp
        src/editor/EditorCommandStack.cpp
        src/editor/CreateGameObjectCommand.cpp
        src/scene/GameObjectId.cpp
        src/scene/Transform.cpp
    )
    target_include_directories(
        NexusCreateGameObjectCommandTests PRIVATE src)
    target_link_libraries(
        NexusCreateGameObjectCommandTests PRIVATE glm::glm)
    add_test(
        NAME NexusCreateGameObjectCommandTests
        COMMAND NexusCreateGameObjectCommandTests)

    add_executable(NexusDeleteGameObjectCommandTests
        tests/editor/DeleteGameObjectCommandTests.cpp
        src/editor/EditorCommandStack.cpp
        src/editor/DeleteGameObjectCommand.cpp
        src/scene/GameObjectId.cpp
        src/scene/Transform.cpp
    )
    target_include_directories(
        NexusDeleteGameObjectCommandTests PRIVATE src)
    target_link_libraries(
        NexusDeleteGameObjectCommandTests PRIVATE glm::glm)
    add_test(
        NAME NexusDeleteGameObjectCommandTests
        COMMAND NexusDeleteGameObjectCommandTests)

    add_executable(NexusDuplicateGameObjectCommandTests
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
        NexusDuplicateGameObjectCommandTests PRIVATE src)
    target_link_libraries(
        NexusDuplicateGameObjectCommandTests PRIVATE glm::glm)
    add_test(
        NAME NexusDuplicateGameObjectCommandTests
        COMMAND NexusDuplicateGameObjectCommandTests)

    add_executable(NexusReparentGameObjectCommandTests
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
        NexusReparentGameObjectCommandTests PRIVATE src)
    target_link_libraries(
        NexusReparentGameObjectCommandTests PRIVATE glm::glm nlohmann_json::nlohmann_json)
    add_test(
        NAME NexusReparentGameObjectCommandTests
        COMMAND NexusReparentGameObjectCommandTests)

    add_executable(NexusScenePickingPolicyTests
        tests/editor/ScenePickingPolicyTests.cpp)
    target_include_directories(
        NexusScenePickingPolicyTests PRIVATE src)
    add_test(
        NAME NexusScenePickingPolicyTests
        COMMAND NexusScenePickingPolicyTests)

    add_executable(NexusEditorTaskViewModelTests
        tests/editor/EditorTaskViewModelTests.cpp
        src/editor/EditorTaskViewModel.cpp)
    target_include_directories(
        NexusEditorTaskViewModelTests PRIVATE src)
    add_test(
        NAME NexusEditorTaskViewModelTests
        COMMAND NexusEditorTaskViewModelTests)

    add_executable(NexusEditorPickerTests
        tests/editor/EditorPickerTests.cpp
        src/editor/EditorPicker.cpp
        src/editor/EditorTheme.cpp)
    target_include_directories(NexusEditorPickerTests PRIVATE src)
    target_link_libraries(NexusEditorPickerTests PRIVATE imgui::imgui)
    add_test(NAME NexusEditorPickerTests COMMAND NexusEditorPickerTests)

    add_executable(NexusEditorThemeTests
        tests/editor/EditorThemeTests.cpp
        src/editor/EditorTheme.cpp)
    target_include_directories(NexusEditorThemeTests PRIVATE src)
    target_link_libraries(NexusEditorThemeTests PRIVATE imgui::imgui)
    add_test(NAME NexusEditorThemeTests COMMAND NexusEditorThemeTests)

    add_executable(NexusHierarchyPresentationTests
        tests/editor/HierarchyPresentationTests.cpp
        src/editor/HierarchyPresentation.cpp
        src/editor/EditorTheme.cpp)
    target_include_directories(NexusHierarchyPresentationTests PRIVATE src)
    target_link_libraries(NexusHierarchyPresentationTests PRIVATE imgui::imgui)
    add_test(NAME NexusHierarchyPresentationTests COMMAND NexusHierarchyPresentationTests)

    add_executable(NexusSelectionOutlineTests
        tests/editor/SelectionOutlineTests.cpp src/scene/GameObjectId.cpp)
    target_include_directories(NexusSelectionOutlineTests PRIVATE src)
    add_test(NAME NexusSelectionOutlineTests COMMAND NexusSelectionOutlineTests)

    add_executable(NexusModelAssetDropTests
        tests/editor/ModelAssetDropTests.cpp src/scene/GameObjectId.cpp)
    target_include_directories(NexusModelAssetDropTests PRIVATE src)
    target_link_libraries(NexusModelAssetDropTests PRIVATE glm::glm)
    add_test(NAME NexusModelAssetDropTests COMMAND NexusModelAssetDropTests)

    add_executable(NexusEditorConsoleTests
        tests/editor/EditorConsoleTests.cpp
        src/editor/EditorConsole.cpp
        src/editor/EditorTheme.cpp
        src/core/Log.cpp)
    target_include_directories(NexusEditorConsoleTests PRIVATE src)
    target_link_libraries(NexusEditorConsoleTests PRIVATE
        imgui::imgui spdlog::spdlog)
    if(WIN32)
        target_link_libraries(NexusEditorConsoleTests PRIVATE shell32)
    endif()
    add_test(NAME NexusEditorConsoleTests COMMAND NexusEditorConsoleTests)

    add_executable(NexusEditorSceneManagementTests
        tests/editor/EditorSceneManagementTests.cpp
        src/core/ProjectContext.cpp
        src/core/ProjectSettingsService.cpp
        src/editor/EditorSceneDocumentState.cpp
        src/editor/SceneRevisionState.cpp
        src/editor/EditorSceneSession.cpp
    )
    target_link_libraries(
        NexusEditorSceneManagementTests
        PRIVATE nlohmann_json::nlohmann_json)
    target_include_directories(
        NexusEditorSceneManagementTests PRIVATE src)
    add_test(
        NAME NexusEditorSceneManagementTests
        COMMAND NexusEditorSceneManagementTests)

    add_executable(NexusUIEditorPanelStateTests
        tests/editor/UIEditorPanelStateTests.cpp
        src/scene/GameObjectId.cpp)
    target_include_directories(NexusUIEditorPanelStateTests PRIVATE src)
    target_link_libraries(NexusUIEditorPanelStateTests PRIVATE imgui::imgui)
    add_test(NAME NexusUIEditorPanelStateTests COMMAND NexusUIEditorPanelStateTests)

    add_executable(NexusUIEditorPreviewTests
        tests/editor/UIEditorPreviewTests.cpp
        src/input/InputDeviceState.cpp
        src/input/InputRouter.cpp
        src/editor/UIEditorPreview.cpp
        src/runtime/ui/UIRuntimeLayoutSystem.cpp
        src/runtime/ui/UIDrawCommand.cpp
        src/runtime/ui/UITextLayout.cpp
        src/runtime/ui/RuntimeFont.cpp
        src/scene/GameObjectId.cpp)
    target_include_directories(NexusUIEditorPreviewTests PRIVATE src ${STB_INCLUDE_DIR})
    target_compile_definitions(NexusUIEditorPreviewTests PRIVATE
        NEXUS_TEST_FONT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/assets/editor/fonts")
    add_test(NAME NexusUIEditorPreviewTests COMMAND NexusUIEditorPreviewTests)

    add_executable(NexusRuntimeUIRotationValidationTests
        tests/rhi/RuntimeUIRotationValidationTests.cpp
        src/rhi/vulkan/ui/RuntimeUIRenderPass.cpp src/VulkanOffscreenRenderTarget.cpp src/VulkanBufferUtils.cpp
        src/runtime/ui/RuntimeFont.cpp src/scene/GameObjectId.cpp src/core/Log.cpp)
    target_include_directories(NexusRuntimeUIRotationValidationTests PRIVATE src ${STB_INCLUDE_DIR})
    target_link_libraries(NexusRuntimeUIRotationValidationTests PRIVATE Vulkan::Vulkan glfw glm::glm spdlog::spdlog)
    target_compile_definitions(NexusRuntimeUIRotationValidationTests PRIVATE PREVIEW_SHADER_DIR="${SHADER_BINARY_DIR}" UI_TEST_FONT_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/assets/editor/fonts")
    add_dependencies(NexusRuntimeUIRotationValidationTests CompileShaders)
    add_test(NAME NexusRuntimeUIRotationValidationTests COMMAND NexusRuntimeUIRotationValidationTests)
    set_tests_properties(NexusRuntimeUIRotationValidationTests PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)

    add_executable(NexusPlayModeIdentityTests
        tests/editor/PlayModeIdentityTests.cpp
        src/editor/PlayModeIdentity.cpp)
    target_include_directories(NexusPlayModeIdentityTests PRIVATE src)
    add_test(NAME NexusPlayModeIdentityTests COMMAND NexusPlayModeIdentityTests)

    add_executable(NexusEditorPlayModeControllerTests
        tests/editor/EditorPlayModeControllerTests.cpp
        src/editor/EditorPlayModeController.cpp)
    target_include_directories(NexusEditorPlayModeControllerTests PRIVATE src)
    add_test(
        NAME NexusEditorPlayModeControllerTests
        COMMAND NexusEditorPlayModeControllerTests)

    add_executable(NexusPlayEnterPreflightTests
        tests/editor/PlayEnterPreflightTests.cpp
        src/editor/PlayEnterPreflight.cpp
        src/editor/EditorPlayModeController.cpp)
    target_include_directories(NexusPlayEnterPreflightTests PRIVATE src)
    add_test(
        NAME NexusPlayEnterPreflightTests
        COMMAND NexusPlayEnterPreflightTests)

    add_executable(NexusEditorHierarchyFilterTests
        tests/editor/EditorHierarchyFilterTests.cpp
        src/editor/EditorHierarchyFilter.cpp
        src/assets/core/AssetBounds.cpp
    )
    target_include_directories(
        NexusEditorHierarchyFilterTests PRIVATE src)
    target_link_libraries(
        NexusEditorHierarchyFilterTests PRIVATE glm::glm)
    add_test(
        NAME NexusEditorHierarchyFilterTests
        COMMAND NexusEditorHierarchyFilterTests)

    add_executable(NexusModelInstanceTests
        tests/scene/ModelInstanceTests.cpp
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
    target_link_libraries(NexusModelInstanceTests PRIVATE
        Vulkan::Vulkan glm::glm spdlog::spdlog)
    add_test(NAME NexusModelInstanceTests COMMAND NexusModelInstanceTests)

    add_executable(NexusModelInitialCoverageTests
        tests/scene/ModelInitialCoverageTests.cpp
        src/scene/ModelInitialCoverage.cpp
    )
    add_test(
        NAME NexusModelInitialCoverageTests
        COMMAND NexusModelInitialCoverageTests)

    add_executable(NexusChunkPriorityCalculatorTests
        tests/scene/ChunkPriorityCalculatorTests.cpp
        src/assets/core/AssetBounds.cpp
        src/scene/Frustum.cpp
        src/scene/ChunkPriorityCalculator.cpp
    )
    target_link_libraries(
        NexusChunkPriorityCalculatorTests PRIVATE glm::glm)
    add_test(
        NAME NexusChunkPriorityCalculatorTests
        COMMAND NexusChunkPriorityCalculatorTests)

    add_executable(NexusChunkDemandSetTests
        tests/scene/ChunkDemandSetTests.cpp
        src/scene/ChunkDemandSet.cpp
    )
    add_test(
        NAME NexusChunkDemandSetTests
        COMMAND NexusChunkDemandSetTests)

    add_executable(NexusModelRuntimeResourceReferenceTests
        tests/scene/ModelRuntimeResourceReferenceTests.cpp
        src/scene/ModelRuntimeResourceReferences.cpp
    )
    add_executable(NexusFrameDiagnosticsTests tests/core/FrameDiagnosticsTests.cpp)
    add_test(NAME NexusFrameDiagnosticsTests COMMAND NexusFrameDiagnosticsTests)
    add_test(
        NAME NexusModelRuntimeResourceReferenceTests
        COMMAND NexusModelRuntimeResourceReferenceTests)

    add_executable(NexusLodResidencyControllerTests
        tests/scene/LodResidencyControllerTests.cpp
        src/scene/LodResidencyController.cpp
    )
    add_test(
        NAME NexusLodResidencyControllerTests
        COMMAND NexusLodResidencyControllerTests)

    add_executable(NexusAssetRegistryTests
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
    target_link_libraries(NexusAssetRegistryTests PRIVATE nlohmann_json::nlohmann_json glm::glm)
    add_test(NAME NexusAssetRegistryTests COMMAND NexusAssetRegistryTests)

    add_executable(NexusAssetImportTests
        tests/assets/AssimpMeshImporterTests.cpp
        src/assets/core/AssetBounds.cpp
        src/assets/model/MeshVertexStreams.cpp
        src/assets/model/ModelMeshAsset.cpp
        src/assets/model/ModelAsset.cpp
        src/assets/texture/TextureAsset.cpp
        src/assets/material/CpuMaterialAsset.cpp
        src/assets/import/ImportTypes.cpp
    )
    target_link_libraries(NexusAssetImportTests PRIVATE NexusAssimpImporter glm::glm)
    add_test(NAME NexusAssetImportTests COMMAND NexusAssetImportTests)

    add_executable(NexusTextureColorSpaceTests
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
        NexusTextureColorSpaceTests
        PRIVATE Vulkan::Vulkan glfw spdlog::spdlog)
    add_test(
        NAME NexusTextureColorSpaceTests
        COMMAND NexusTextureColorSpaceTests)

    add_executable(NexusModelArtifactTests
        tests/assets/ModelArtifactTests.cpp
        src/editor/ProjectFileOperations.cpp
        src/core/ProjectContext.cpp
        src/editor/preview/ModelPreviewSource.cpp
        src/assets/CpuAssetCache.cpp
        src/assets/artifact/ArtifactHeader.cpp
        src/assets/artifact/ModelArtifact.cpp
        src/assets/artifact/ModelContainerArtifact.cpp
        src/assets/artifact/PersistentArtifactRegistry.cpp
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
        NexusModelArtifactTests
        PRIVATE
            nlohmann_json::nlohmann_json
            glm::glm
            NexusAssimpImporter
            Threads::Threads)
    add_test(NAME NexusModelArtifactTests COMMAND NexusModelArtifactTests)

    add_executable(NexusAssetLoadJobTests
        tests/assets/AssetLoadJobTests.cpp
        src/assets/AssetLoadJob.cpp
        src/assets/CpuAssetCache.cpp
        src/assets/artifact/ArtifactHeader.cpp
        src/assets/artifact/ModelArtifact.cpp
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
        NexusAssetLoadJobTests
        PRIVATE nlohmann_json::nlohmann_json glm::glm Threads::Threads)
    add_test(NAME NexusAssetLoadJobTests COMMAND NexusAssetLoadJobTests)

    add_executable(NexusStagingBufferPoolTests
        tests/rhi/StagingBufferPoolTests.cpp
        src/rhi/vulkan/StagingBufferPool.cpp
        src/VulkanBufferUtils.cpp
    )
    target_link_libraries(
        NexusStagingBufferPoolTests PRIVATE Vulkan::Vulkan glfw)
    add_test(
        NAME NexusStagingBufferPoolTests
        COMMAND NexusStagingBufferPoolTests)

    add_executable(NexusGpuUploadQueueShutdownTests
        tests/rhi/GpuUploadQueueShutdownTests.cpp
        src/rhi/vulkan/GpuUploadQueue.cpp
        src/rhi/vulkan/StagingBufferPool.cpp
        src/VulkanBufferUtils.cpp
        src/core/Log.cpp
    )
    target_link_libraries(
        NexusGpuUploadQueueShutdownTests
        PRIVATE Vulkan::Vulkan glfw spdlog::spdlog)
    add_test(
        NAME NexusGpuUploadQueueShutdownTests
        COMMAND NexusGpuUploadQueueShutdownTests)

    add_executable(NexusGpuPageAllocatorTests
        tests/rhi/GpuPageAllocatorTests.cpp
        src/rhi/vulkan/GpuPageAllocator.cpp
    )
    target_link_libraries(
        NexusGpuPageAllocatorTests PRIVATE Vulkan::Vulkan glfw)
    add_test(
        NAME NexusGpuPageAllocatorTests
        COMMAND NexusGpuPageAllocatorTests)

    add_executable(NexusChunkResidencyManagerTests
        tests/rhi/ChunkResidencyManagerTests.cpp
        src/rhi/vulkan/ChunkResidencyManager.cpp
    )
    target_link_libraries(
        NexusChunkResidencyManagerTests PRIVATE Vulkan::Vulkan glfw)
    add_test(
        NAME NexusChunkResidencyManagerTests
        COMMAND NexusChunkResidencyManagerTests)

    add_executable(NexusChunkGpuUploadSchedulerTests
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
        NexusChunkGpuUploadSchedulerTests
        PRIVATE Vulkan::Vulkan glfw glm::glm spdlog::spdlog)
    add_test(
        NAME NexusChunkGpuUploadSchedulerTests
        COMMAND NexusChunkGpuUploadSchedulerTests)

    add_executable(NexusGpuMeshResidencyTests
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
        NexusGpuMeshResidencyTests
        PRIVATE Vulkan::Vulkan glfw glm::glm spdlog::spdlog)
    add_test(
        NAME NexusGpuMeshResidencyTests
        COMMAND NexusGpuMeshResidencyTests)

    add_executable(NexusMeshletVisibilityTests
        tests/rhi/MeshletVisibilityTests.cpp
        src/assets/core/AssetBounds.cpp
        src/scene/Frustum.cpp
        src/rhi/vulkan/MeshletVisibility.cpp
    )
    target_link_libraries(
        NexusMeshletVisibilityTests
        PRIVATE Vulkan::Vulkan glm::glm)
    add_test(
        NAME NexusMeshletVisibilityTests
        COMMAND NexusMeshletVisibilityTests)

    add_executable(NexusViewRenderPolicyTests
        tests/rhi/ViewRenderPolicyTests.cpp)
    add_test(
        NAME NexusViewRenderPolicyTests
        COMMAND NexusViewRenderPolicyTests)

    add_executable(NexusHiZOcclusionControllerTests
        tests/rhi/HiZOcclusionControllerTests.cpp
        src/rhi/vulkan/HiZOcclusionController.cpp
    )
    target_link_libraries(
        NexusHiZOcclusionControllerTests
        PRIVATE glm::glm)
    add_test(
        NAME NexusHiZOcclusionControllerTests
        COMMAND NexusHiZOcclusionControllerTests)

    add_executable(NexusTextureResidencyManagerTests
        tests/rhi/TextureResidencyManagerTests.cpp
        src/rhi/vulkan/TextureResidencyManager.cpp
        src/assets/texture/DefaultTextureAssets.cpp
        src/assets/artifact/ArtifactHeader.cpp
        src/assets/artifact/ModelArtifact.cpp
        src/assets/registry/AssetRegistryEntry.cpp
        src/assets/core/AssetBounds.cpp
        src/assets/model/MeshVertexStreams.cpp
        src/assets/model/ModelMeshAsset.cpp
        src/assets/model/ModelAsset.cpp
        src/assets/texture/TextureAsset.cpp
        src/assets/material/CpuMaterialAsset.cpp
    )
    target_link_libraries(
        NexusTextureResidencyManagerTests
        PRIVATE nlohmann_json::nlohmann_json glm::glm Threads::Threads)
    add_test(
        NAME NexusTextureResidencyManagerTests
        COMMAND NexusTextureResidencyManagerTests)

    add_executable(NexusVulkanBufferPagePoolTests
        tests/rhi/VulkanBufferPagePoolTests.cpp
        src/assets/core/AssetBounds.cpp
        src/rhi/vulkan/GpuPageAllocator.cpp
        src/rhi/vulkan/VulkanBufferPagePool.cpp
    )
    target_link_libraries(
        NexusVulkanBufferPagePoolTests PRIVATE Vulkan::Vulkan glfw)
    add_test(
        NAME NexusVulkanBufferPagePoolTests
        COMMAND NexusVulkanBufferPagePoolTests)

    add_executable(NexusProjectPanelStateTests
        tests/editor/ProjectPanelStateTests.cpp
        src/scene/GameObjectId.cpp
        src/editor/EditorSelection.cpp)
    target_include_directories(NexusProjectPanelStateTests PRIVATE src)
    add_test(NAME NexusProjectPanelStateTests COMMAND NexusProjectPanelStateTests)

    add_executable(NexusAssetGridLayoutTests
        tests/editor/AssetGridLayoutTests.cpp
        src/editor/EditorTheme.cpp
        src/editor/ProjectDirectoryCache.cpp)
    target_include_directories(NexusAssetGridLayoutTests PRIVATE src)
    target_link_libraries(NexusAssetGridLayoutTests PRIVATE imgui::imgui Threads::Threads)
    add_test(NAME NexusAssetGridLayoutTests COMMAND NexusAssetGridLayoutTests)

    add_executable(NexusProjectDirectoryCacheTests
        tests/editor/ProjectDirectoryCacheTests.cpp
        src/editor/ProjectDirectoryCache.cpp
    )
    target_link_libraries(
        NexusProjectDirectoryCacheTests PRIVATE Threads::Threads)
    add_test(
        NAME NexusProjectDirectoryCacheTests
        COMMAND NexusProjectDirectoryCacheTests)

    add_executable(NexusProjectDirectoryDisplayListTests
        tests/editor/ProjectDirectoryDisplayListTests.cpp
        src/editor/ProjectDirectoryCache.cpp)
    target_include_directories(NexusProjectDirectoryDisplayListTests PRIVATE src)
    target_link_libraries(NexusProjectDirectoryDisplayListTests PRIVATE Threads::Threads)
    add_test(NAME NexusProjectDirectoryDisplayListTests COMMAND NexusProjectDirectoryDisplayListTests)

    add_executable(NexusProjectAssetEventQueueTests
        tests/editor/ProjectAssetEventQueueTests.cpp
        src/editor/ProjectAssetEventQueue.cpp
    )
    add_test(
        NAME NexusProjectAssetEventQueueTests
        COMMAND NexusProjectAssetEventQueueTests)

    add_executable(NexusScriptCreationModelTests tests/editor/ScriptCreationModelTests.cpp)
    target_include_directories(NexusScriptCreationModelTests PRIVATE src)
    add_test(NAME NexusScriptCreationModelTests COMMAND NexusScriptCreationModelTests)
    add_executable(NexusScriptSourceMonitorTests tests/editor/ScriptSourceMonitorTests.cpp src/editor/ScriptSourceState.cpp)
    target_include_directories(NexusScriptSourceMonitorTests PRIVATE src)
    target_link_libraries(NexusScriptSourceMonitorTests PRIVATE nlohmann_json::nlohmann_json Threads::Threads)
    add_test(NAME NexusScriptSourceMonitorTests COMMAND NexusScriptSourceMonitorTests)

    add_executable(NexusScriptCompilationServiceTests
        tests/editor/ScriptCompilationServiceTests.cpp
        src/editor/ScriptCompileJob.cpp
        src/editor/ScriptSourceState.cpp
        src/editor/ScriptCompilationService.cpp
        src/editor/EditorTaskViewModel.cpp
        src/assets/registry/AssetRegistry.cpp
        src/assets/registry/AssetRegistryEntry.cpp
        src/core/Log.cpp)
    target_include_directories(NexusScriptCompilationServiceTests PRIVATE src)
    target_link_libraries(NexusScriptCompilationServiceTests PRIVATE
        nlohmann_json::nlohmann_json spdlog::spdlog Threads::Threads)
    add_test(NAME NexusScriptCompilationServiceTests
        COMMAND NexusScriptCompilationServiceTests)

    add_executable(NexusScriptCompileJobIntegrationTests
        tests/editor/ScriptCompileJobIntegrationTests.cpp
        src/editor/ScriptCompileJob.cpp
        src/editor/ScriptSourceState.cpp)
    target_include_directories(NexusScriptCompileJobIntegrationTests PRIVATE src)
    target_link_libraries(NexusScriptCompileJobIntegrationTests PRIVATE
        nlohmann_json::nlohmann_json Threads::Threads)
    target_compile_definitions(NexusScriptCompileJobIntegrationTests PRIVATE
        NEXUS_TEST_SCRIPT_CORE="${CMAKE_SOURCE_DIR}/managed/Nexus.ScriptCore/bin/$<CONFIG>/net10.0/Nexus.ScriptCore.dll"
        NEXUS_TEST_SCRIPT_COMPILER="${CMAKE_SOURCE_DIR}/tools/Nexus.ScriptCompiler/bin/$<CONFIG>/net10.0/Nexus.ScriptCompiler.exe")
    add_test(NAME NexusScriptCompileJobIntegrationTests
        COMMAND NexusScriptCompileJobIntegrationTests)
    set_tests_properties(NexusScriptCompileJobIntegrationTests PROPERTIES
        FIXTURES_REQUIRED NexusManagedRuntime)

    add_executable(NexusModelDeleteLifecycleTests
        tests/editor/ModelDeleteLifecycleTests.cpp
        src/editor/ModelDeleteJob.cpp
        src/editor/ProjectDirectoryCache.cpp
        src/PrimitiveMeshFactory.cpp
        ${NEXUS_CORE_SOURCES}
        ${NEXUS_ASSET_SOURCES}
        ${NEXUS_SCENE_SOURCES}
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
        NexusModelDeleteLifecycleTests PRIVATE ${STB_INCLUDE_DIR})
    target_link_libraries(
        NexusModelDeleteLifecycleTests
        PRIVATE
            Vulkan::Vulkan
            glfw
            glm::glm
            spdlog::spdlog
            nlohmann_json::nlohmann_json
            NexusAssimpImporter
            Threads::Threads)
    add_test(
        NAME NexusModelDeleteLifecycleTests
        COMMAND NexusModelDeleteLifecycleTests)

    add_executable(NexusComponentPropertyRegistryTests
        tests/scene/ComponentPropertyRegistryTests.cpp
        src/editor/EditorCommandStack.cpp
        src/editor/EditorTransaction.cpp
        src/editor/ComponentPropertyCommand.cpp
        src/editor/ScriptInspectorModel.cpp
        src/editor/SetMaterialReferenceCommand.cpp
        src/editor/SetMeshReferenceCommand.cpp
        src/editor/SetModelReferenceCommand.cpp
        src/PrimitiveMeshFactory.cpp
        ${NEXUS_CORE_SOURCES}
        ${NEXUS_ASSET_SOURCES}
        ${NEXUS_SCENE_SOURCES}
        src/rhi/vulkan/GpuBuffer.cpp
        src/rhi/vulkan/GpuMesh.cpp
        src/rhi/vulkan/GpuPageAllocator.cpp
        src/rhi/vulkan/GpuUploadQueue.cpp
        src/rhi/vulkan/StagingBufferPool.cpp
        src/rhi/vulkan/VulkanBufferPagePool.cpp
        src/VulkanBufferUtils.cpp
        src/VulkanMesh.cpp)
    target_include_directories(
        NexusComponentPropertyRegistryTests PRIVATE ${STB_INCLUDE_DIR})
    target_link_libraries(
        NexusComponentPropertyRegistryTests PRIVATE
        Vulkan::Vulkan glfw glm::glm spdlog::spdlog
        nlohmann_json::nlohmann_json NexusAssimpImporter Threads::Threads)
    add_test(NAME NexusComponentPropertyRegistryTests
        COMMAND NexusComponentPropertyRegistryTests)

    add_executable(NexusComponentDescriptorRegistryTests
        tests/editor/ComponentDescriptorRegistryTests.cpp
        src/editor/ComponentDescriptorRegistry.cpp)
    add_test(NAME NexusComponentDescriptorRegistryTests
        COMMAND NexusComponentDescriptorRegistryTests)

    add_executable(NexusAssetPreviewRegistryTests
        tests/editor/AssetPreviewRegistryTests.cpp
        src/editor/preview/AssetPreviewRegistry.cpp)
    target_include_directories(NexusAssetPreviewRegistryTests PRIVATE src)
    add_test(NAME NexusAssetPreviewRegistryTests
        COMMAND NexusAssetPreviewRegistryTests)

    add_executable(NexusAssetPreviewServiceTests
        tests/editor/AssetPreviewServiceTests.cpp
        src/editor/preview/AssetPreviewRegistry.cpp
        src/editor/preview/AssetPreviewService.cpp
        src/editor/EditorTaskViewModel.cpp)
    target_include_directories(NexusAssetPreviewServiceTests PRIVATE src)
    add_test(NAME NexusAssetPreviewServiceTests
        COMMAND NexusAssetPreviewServiceTests)

    add_executable(NexusAssetPreviewApplicationSessionTests
        tests/editor/AssetPreviewApplicationSessionTests.cpp
        src/editor/preview/AssetPreviewApplicationSession.cpp
        src/editor/preview/AssetPreviewService.cpp
        src/editor/preview/AssetPreviewRegistry.cpp
        src/editor/EditorTaskViewModel.cpp)
    target_include_directories(NexusAssetPreviewApplicationSessionTests PRIVATE src)
    add_test(NAME NexusAssetPreviewApplicationSessionTests
        COMMAND NexusAssetPreviewApplicationSessionTests)

    add_executable(NexusTexturePreviewValidationTests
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
    target_include_directories(NexusTexturePreviewValidationTests PRIVATE src)
    target_link_libraries(NexusTexturePreviewValidationTests PRIVATE Vulkan::Vulkan glfw spdlog::spdlog Threads::Threads)
    add_test(NAME NexusTexturePreviewValidationTests COMMAND NexusTexturePreviewValidationTests)
    set_tests_properties(NexusTexturePreviewValidationTests PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 20)
    add_executable(NexusTexturePreviewGpuBridgeTests
        tests/editor/TexturePreviewGpuBridgeTests.cpp
        src/editor/preview/TexturePreviewGpuBridge.cpp
        src/editor/preview/AssetPreviewService.cpp
        src/editor/preview/AssetPreviewRegistry.cpp
        src/editor/EditorTaskViewModel.cpp)
    target_include_directories(NexusTexturePreviewGpuBridgeTests PRIVATE src)
    target_link_libraries(NexusTexturePreviewGpuBridgeTests PRIVATE Threads::Threads)
    add_test(NAME NexusTexturePreviewGpuBridgeTests COMMAND NexusTexturePreviewGpuBridgeTests)
    add_executable(NexusTexturePreviewProviderTests
        tests/editor/TexturePreviewProviderTests.cpp
        src/editor/preview/AssetPreviewRegistry.cpp
        src/editor/preview/AssetPreviewService.cpp
        src/editor/EditorTaskViewModel.cpp
        src/editor/preview/TexturePreviewProvider.cpp
        src/assets/texture/TextureAsset.cpp)
    target_include_directories(NexusTexturePreviewProviderTests PRIVATE src ${STB_INCLUDE_DIR})
    target_link_libraries(NexusTexturePreviewProviderTests PRIVATE Threads::Threads)
    add_test(NAME NexusTexturePreviewProviderTests COMMAND NexusTexturePreviewProviderTests)
    add_executable(NexusMaterialPreviewProviderTests
        tests/editor/MaterialPreviewProviderTests.cpp
        src/editor/preview/AssetPreviewRegistry.cpp
        src/editor/preview/MaterialPreviewProvider.cpp
        src/assets/material/CpuMaterialAsset.cpp
        src/assets/texture/TextureAsset.cpp)
    target_include_directories(NexusMaterialPreviewProviderTests PRIVATE src)
    target_link_libraries(NexusMaterialPreviewProviderTests PRIVATE glm::glm)
    add_test(NAME NexusMaterialPreviewProviderTests
        COMMAND NexusMaterialPreviewProviderTests)

    add_executable(NexusModelPreviewProviderTests
        tests/editor/ModelPreviewProviderTests.cpp
        src/editor/preview/AssetPreviewRegistry.cpp
        src/editor/preview/ModelPreviewProvider.cpp
        src/assets/core/AssetBounds.cpp)
    target_include_directories(NexusModelPreviewProviderTests PRIVATE src)
    target_link_libraries(NexusModelPreviewProviderTests PRIVATE glm::glm)
    add_test(NAME NexusModelPreviewProviderTests
        COMMAND NexusModelPreviewProviderTests)

    add_executable(NexusInspectorComponentMenuTests
        tests/editor/InspectorComponentMenuTests.cpp
        src/editor/InspectorComponentMenu.cpp
        src/editor/ComponentDescriptorRegistry.cpp)
    add_test(NAME NexusInspectorComponentMenuTests
        COMMAND NexusInspectorComponentMenuTests)

    add_executable(NexusComponentSnapshotTests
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
    target_link_libraries(NexusComponentSnapshotTests PRIVATE glm::glm)
    add_test(NAME NexusComponentSnapshotTests COMMAND NexusComponentSnapshotTests)

    add_executable(NexusSceneComponentMutationTests
        tests/scene/SceneComponentMutationTests.cpp
        src/runtime/ui/UIRuntimeLayoutSystem.cpp
        src/runtime/ui/UIDrawCommand.cpp
        src/runtime/ui/RuntimeFont.cpp
        src/runtime/ui/UITextLayout.cpp
        src/PrimitiveMeshFactory.cpp
        ${NEXUS_CORE_SOURCES}
        ${NEXUS_ASSET_SOURCES}
        ${NEXUS_SCENE_SOURCES}
        src/rhi/vulkan/GpuBuffer.cpp
        src/rhi/vulkan/GpuMesh.cpp
        src/rhi/vulkan/GpuPageAllocator.cpp
        src/rhi/vulkan/GpuUploadQueue.cpp
        src/rhi/vulkan/StagingBufferPool.cpp
        src/rhi/vulkan/VulkanBufferPagePool.cpp
        src/VulkanBufferUtils.cpp
        src/VulkanMesh.cpp)
    target_include_directories(
        NexusSceneComponentMutationTests PRIVATE src ${STB_INCLUDE_DIR})
    target_compile_definitions(NexusSceneComponentMutationTests PRIVATE
        NEXUS_TEST_FONT_ROOT="${CMAKE_SOURCE_DIR}/assets/editor/fonts")
    target_link_libraries(
        NexusSceneComponentMutationTests PRIVATE
        Vulkan::Vulkan glfw glm::glm spdlog::spdlog
        nlohmann_json::nlohmann_json NexusAssimpImporter Threads::Threads)
    add_test(NAME NexusSceneComponentMutationTests
        COMMAND NexusSceneComponentMutationTests)

    add_executable(NexusBuiltinPrimitiveTests
        tests/scene/BuiltinPrimitiveTests.cpp
        src/PrimitiveMeshFactory.cpp
        ${NEXUS_CORE_SOURCES}
        ${NEXUS_ASSET_SOURCES}
        ${NEXUS_SCENE_SOURCES}
        src/rhi/vulkan/GpuBuffer.cpp
        src/rhi/vulkan/GpuMesh.cpp
        src/rhi/vulkan/GpuPageAllocator.cpp
        src/rhi/vulkan/GpuUploadQueue.cpp
        src/rhi/vulkan/StagingBufferPool.cpp
        src/rhi/vulkan/VulkanBufferPagePool.cpp
        src/VulkanBufferUtils.cpp
        src/VulkanMesh.cpp)
    target_include_directories(
        NexusBuiltinPrimitiveTests PRIVATE ${STB_INCLUDE_DIR})
    target_link_libraries(NexusBuiltinPrimitiveTests PRIVATE
        Vulkan::Vulkan glfw glm::glm spdlog::spdlog
        nlohmann_json::nlohmann_json NexusAssimpImporter Threads::Threads)
    add_test(NAME NexusBuiltinPrimitiveTests COMMAND NexusBuiltinPrimitiveTests)

    add_executable(NexusSceneAuthoringSnapshotTests
        tests/scene/SceneAuthoringSnapshotTests.cpp
        src/PrimitiveMeshFactory.cpp
        ${NEXUS_CORE_SOURCES}
        ${NEXUS_ASSET_SOURCES}
        ${NEXUS_SCENE_SOURCES}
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
        NexusSceneAuthoringSnapshotTests PRIVATE src ${STB_INCLUDE_DIR})
    target_link_libraries(
        NexusSceneAuthoringSnapshotTests PRIVATE
        Vulkan::Vulkan glfw glm::glm spdlog::spdlog
        nlohmann_json::nlohmann_json NexusAssimpImporter Threads::Threads)
    add_test(NAME NexusSceneAuthoringSnapshotTests
        COMMAND NexusSceneAuthoringSnapshotTests)

    add_executable(NexusPrefabDataTests
        tests/scene/PrefabDataTests.cpp
        src/editor/InstantiatePrefabCommand.cpp
        src/editor/PrefabInstanceCommand.cpp
        src/editor/PrefabCreationProjectUpdater.cpp
        src/editor/PrefabSourceLinkService.cpp
        src/editor/ProjectAssetEventQueue.cpp
        src/editor/ProjectDirectoryCache.cpp
        src/PrimitiveMeshFactory.cpp
        ${NEXUS_CORE_SOURCES}
        ${NEXUS_ASSET_SOURCES}
        ${NEXUS_SCENE_SOURCES}
        src/rhi/vulkan/GpuBuffer.cpp
        src/rhi/vulkan/GpuMesh.cpp
        src/rhi/vulkan/GpuPageAllocator.cpp
        src/rhi/vulkan/GpuUploadQueue.cpp
        src/rhi/vulkan/StagingBufferPool.cpp
        src/rhi/vulkan/VulkanBufferPagePool.cpp
        src/VulkanBufferUtils.cpp
        src/VulkanMesh.cpp)
    target_include_directories(NexusPrefabDataTests PRIVATE src ${STB_INCLUDE_DIR})
    target_link_libraries(NexusPrefabDataTests PRIVATE
        Vulkan::Vulkan glfw glm::glm spdlog::spdlog
        nlohmann_json::nlohmann_json NexusAssimpImporter Threads::Threads)
    add_test(NAME NexusPrefabDataTests COMMAND NexusPrefabDataTests)

    add_executable(NexusCandidateSceneStateTests
        tests/scene/CandidateSceneStateTests.cpp
        src/PrimitiveMeshFactory.cpp
        ${NEXUS_CORE_SOURCES}
        ${NEXUS_ASSET_SOURCES}
        ${NEXUS_SCENE_SOURCES}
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
        NexusCandidateSceneStateTests PRIVATE src ${STB_INCLUDE_DIR})
    target_link_libraries(
        NexusCandidateSceneStateTests PRIVATE
        Vulkan::Vulkan glfw glm::glm spdlog::spdlog
        nlohmann_json::nlohmann_json NexusAssimpImporter Threads::Threads)
    add_test(NAME NexusCandidateSceneStateTests
        COMMAND NexusCandidateSceneStateTests)

    add_executable(NexusSceneRestoreTransactionTests
        tests/scene/SceneRestoreTransactionTests.cpp
        src/editor/SceneRevisionState.cpp
        src/PrimitiveMeshFactory.cpp
        ${NEXUS_CORE_SOURCES}
        ${NEXUS_ASSET_SOURCES}
        ${NEXUS_SCENE_SOURCES}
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
        NexusSceneRestoreTransactionTests PRIVATE src ${STB_INCLUDE_DIR})
    target_link_libraries(
        NexusSceneRestoreTransactionTests PRIVATE
        Vulkan::Vulkan glfw glm::glm spdlog::spdlog
        nlohmann_json::nlohmann_json NexusAssimpImporter NexusPhysics Threads::Threads)
    add_test(NAME NexusSceneRestoreTransactionTests
        COMMAND NexusSceneRestoreTransactionTests)

    add_executable(NexusRuntimeBehaviorTests
        tests/runtime/RuntimeBehaviorTests.cpp
        src/runtime/RuntimeBehavior.cpp
        src/editor/PlayModeIdentity.cpp
        src/scene/ComponentProperty.cpp
        src/scene/GameObjectId.cpp
        src/scene/Transform.cpp)
    target_include_directories(NexusRuntimeBehaviorTests PRIVATE src)
    target_link_libraries(NexusRuntimeBehaviorTests PRIVATE glm::glm)
    add_test(NAME NexusRuntimeBehaviorTests COMMAND NexusRuntimeBehaviorTests)

    add_executable(NexusScriptRuntimeContractTests
        tests/runtime/ScriptRuntimeContractTests.cpp
        src/runtime/ScriptRuntime.cpp
        src/runtime/RuntimeBehavior.cpp
        src/scene/ScriptComponent.cpp
        src/scene/BehaviorComponent.cpp
        src/scene/ComponentProperty.cpp
        src/scene/GameObjectId.cpp
        src/scene/Transform.cpp
        src/editor/PlayModeIdentity.cpp)
    target_include_directories(NexusScriptRuntimeContractTests PRIVATE src)
    target_link_libraries(NexusScriptRuntimeContractTests PRIVATE glm::glm)
    add_test(NAME NexusScriptRuntimeContractTests
        COMMAND NexusScriptRuntimeContractTests)

    add_executable(NexusCSharpScriptRuntimeTests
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
    target_include_directories(NexusCSharpScriptRuntimeTests PRIVATE src)
    target_link_libraries(NexusCSharpScriptRuntimeTests PRIVATE
        glm::glm nlohmann_json::nlohmann_json)
    add_test(NAME NexusCSharpScriptRuntimeTests
        COMMAND NexusCSharpScriptRuntimeTests)
    set_tests_properties(NexusCSharpScriptRuntimeTests PROPERTIES
        LABELS "Runtime;NoVulkan")

    add_executable(NexusDirectionalShadowViewBuilderTests
        tests/scene/DirectionalShadowViewBuilderTests.cpp
        src/scene/DirectionalShadowViewBuilder.cpp
        src/scene/DirectionalLightComponent.cpp
        src/scene/Frustum.cpp
        src/scene/Transform.cpp
        src/scene/GameObjectId.cpp
        src/assets/core/AssetBounds.cpp)
    target_include_directories(NexusDirectionalShadowViewBuilderTests PRIVATE src)
    target_link_libraries(NexusDirectionalShadowViewBuilderTests PRIVATE glm::glm)
    add_test(NAME NexusDirectionalShadowViewBuilderTests
        COMMAND NexusDirectionalShadowViewBuilderTests)

    add_executable(NexusDirectionalShadowMaterialTests
        tests/scene/DirectionalShadowMaterialTests.cpp
        src/scene/DirectionalShadowMaterial.cpp
        src/scene/GameObjectId.cpp
        src/assets/core/AssetBounds.cpp)
    target_include_directories(NexusDirectionalShadowMaterialTests PRIVATE src)
    target_link_libraries(NexusDirectionalShadowMaterialTests PRIVATE glm::glm)
    add_test(NAME NexusDirectionalShadowMaterialTests
        COMMAND NexusDirectionalShadowMaterialTests)

    add_executable(NexusShadowCasterCollectorTests
        tests/scene/ShadowCasterCollectorTests.cpp
        src/scene/ShadowCasterCollector.cpp
        src/scene/Frustum.cpp
        src/scene/GameObjectId.cpp
        src/assets/core/AssetBounds.cpp)
    target_include_directories(NexusShadowCasterCollectorTests PRIVATE src)
    target_link_libraries(NexusShadowCasterCollectorTests PRIVATE glm::glm)
    add_test(NAME NexusShadowCasterCollectorTests
        COMMAND NexusShadowCasterCollectorTests)

    add_executable(NexusVulkanDirectionalShadowSystemTests
        tests/rhi/VulkanDirectionalShadowSystemTests.cpp
        src/rhi/vulkan/VulkanDirectionalShadowSystem.cpp
        src/rhi/vulkan/VulkanDirectionalShadowDepthPass.cpp
        src/VulkanBufferUtils.cpp
        src/scene/GameObjectId.cpp
        src/assets/core/AssetBounds.cpp)
    target_include_directories(NexusVulkanDirectionalShadowSystemTests PRIVATE src)
    target_link_libraries(NexusVulkanDirectionalShadowSystemTests PRIVATE Vulkan::Vulkan glfw)
    add_test(NAME NexusVulkanDirectionalShadowSystemTests
        COMMAND NexusVulkanDirectionalShadowSystemTests)

    add_executable(NexusVulkanAssetPreviewRendererTests
        src/editor/preview/ModelPreviewProvider.cpp
        tests/rhi/VulkanAssetPreviewRendererTests.cpp
        src/rhi/vulkan/preview/PreviewRenderTarget.cpp
        src/rhi/vulkan/preview/VulkanAssetPreviewRenderer.cpp
        src/editor/preview/AssetPreviewRegistry.cpp
        src/assets/core/AssetBounds.cpp
        src/VulkanBufferUtils.cpp)
    target_include_directories(NexusVulkanAssetPreviewRendererTests PRIVATE src)
    target_link_libraries(NexusVulkanAssetPreviewRendererTests PRIVATE
        Vulkan::Vulkan glm::glm)
    add_test(NAME NexusVulkanAssetPreviewRendererTests
        COMMAND NexusVulkanAssetPreviewRendererTests)

    add_executable(NexusModelPreviewValidationTests
        src/rhi/vulkan/preview/VulkanModelPreviewPublication.cpp
        src/editor/preview/AssetPreviewService.cpp
        src/editor/preview/AssetPreviewRegistry.cpp
        tests/rhi/ModelPreviewValidationTests.cpp
        src/rhi/vulkan/preview/VulkanAssetPreviewRenderer.cpp
        src/rhi/vulkan/preview/PreviewRenderTarget.cpp
        src/editor/preview/ModelPreviewProvider.cpp
        src/assets/core/AssetBounds.cpp src/VulkanBufferUtils.cpp)
    target_include_directories(NexusModelPreviewValidationTests PRIVATE src)
    target_link_libraries(NexusModelPreviewValidationTests PRIVATE Vulkan::Vulkan glm::glm)
    target_compile_definitions(NexusModelPreviewValidationTests PRIVATE PREVIEW_SHADER_DIR="${SHADER_BINARY_DIR}")
    add_dependencies(NexusModelPreviewValidationTests CompileShaders)
    add_test(NAME NexusModelPreviewValidationTests COMMAND NexusModelPreviewValidationTests)
    set_tests_properties(NexusModelPreviewValidationTests PROPERTIES SKIP_RETURN_CODE 77)

    add_executable(NexusRuntimeBehaviorRegistryTests
        tests/runtime/RuntimeBehaviorRegistryTests.cpp
        src/runtime/RuntimeBehaviorRegistry.cpp
        src/runtime/RuntimeBehavior.cpp
        src/scene/BehaviorComponent.cpp
        src/scene/ComponentProperty.cpp
        src/scene/GameObjectId.cpp
        src/scene/Transform.cpp
        src/editor/PlayModeIdentity.cpp)
    target_include_directories(NexusRuntimeBehaviorRegistryTests PRIVATE src)
    target_link_libraries(NexusRuntimeBehaviorRegistryTests PRIVATE glm::glm)
    add_test(NAME NexusRuntimeBehaviorRegistryTests
        COMMAND NexusRuntimeBehaviorRegistryTests)

    add_executable(NexusRuntimeBehaviorWorldTests
        tests/runtime/RuntimeBehaviorWorldTests.cpp
        src/PrimitiveMeshFactory.cpp
        ${NEXUS_CORE_SOURCES}
        ${NEXUS_ASSET_SOURCES}
        ${NEXUS_SCENE_SOURCES}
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
        NexusRuntimeBehaviorWorldTests PRIVATE src ${STB_INCLUDE_DIR})
    target_link_libraries(
        NexusRuntimeBehaviorWorldTests PRIVATE
        Vulkan::Vulkan glfw glm::glm spdlog::spdlog
        nlohmann_json::nlohmann_json NexusAssimpImporter Threads::Threads)
    add_test(NAME NexusRuntimeBehaviorWorldTests
        COMMAND NexusRuntimeBehaviorWorldTests)

    add_executable(NexusAddComponentCommandTests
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
    target_link_libraries(NexusAddComponentCommandTests PRIVATE glm::glm)
    add_test(NAME NexusAddComponentCommandTests
        COMMAND NexusAddComponentCommandTests)

    add_executable(NexusRemoveComponentCommandTests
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
    target_link_libraries(NexusRemoveComponentCommandTests PRIVATE glm::glm)
    add_test(NAME NexusRemoveComponentCommandTests
        COMMAND NexusRemoveComponentCommandTests)

    add_executable(NexusPhysicsFoundationTests
        tests/physics/PhysicsFoundationTests.cpp
        src/scene/GameObjectId.cpp)
    target_link_libraries(NexusPhysicsFoundationTests PRIVATE NexusPhysics)
    add_test(NAME NexusPhysicsFoundationTests COMMAND NexusPhysicsFoundationTests)
    add_executable(NexusPhysicsRuntimeSessionTests
        tests/physics/PhysicsRuntimeSessionTests.cpp
        src/scene/GameObjectId.cpp)
    target_link_libraries(NexusPhysicsRuntimeSessionTests PRIVATE NexusPhysics)
    add_test(NAME NexusPhysicsRuntimeSessionTests COMMAND NexusPhysicsRuntimeSessionTests)
    add_executable(NexusPhysicsContactTests
        tests/physics/PhysicsContactTests.cpp
        src/scene/GameObjectId.cpp)
    target_link_libraries(NexusPhysicsContactTests PRIVATE NexusPhysics)
    add_test(NAME NexusPhysicsContactTests COMMAND NexusPhysicsContactTests)
    add_executable(NexusPhysicsSceneBridgeTests
        tests/physics/PhysicsSceneBridgeTests.cpp
        src/physics/PhysicsSceneBridge.cpp
        src/physics/PhysicsScriptAccess.cpp
        src/PrimitiveMeshFactory.cpp
        ${NEXUS_CORE_SOURCES}
        ${NEXUS_ASSET_SOURCES}
        ${NEXUS_SCENE_SOURCES}
        src/rhi/vulkan/GpuBuffer.cpp
        src/rhi/vulkan/GpuMesh.cpp
        src/rhi/vulkan/GpuPageAllocator.cpp
        src/rhi/vulkan/GpuUploadQueue.cpp
        src/rhi/vulkan/StagingBufferPool.cpp
        src/rhi/vulkan/VulkanBufferPagePool.cpp
        src/VulkanBufferUtils.cpp
        src/VulkanMesh.cpp)
    target_include_directories(NexusPhysicsSceneBridgeTests PRIVATE src ${STB_INCLUDE_DIR})
    target_link_libraries(NexusPhysicsSceneBridgeTests PRIVATE
        NexusPhysics Vulkan::Vulkan glfw glm::glm spdlog::spdlog
        nlohmann_json::nlohmann_json NexusAssimpImporter Threads::Threads)
    add_test(NAME NexusPhysicsSceneBridgeTests COMMAND NexusPhysicsSceneBridgeTests)
endif()

# Test sources use assert() for both checks and fixture setup. Keep those
# expressions active in Release so CTest cannot silently skip setup or hang.
# Apply this only to sources under tests/, not to product sources/targets.
if(BUILD_TESTING AND MSVC)
    file(GLOB_RECURSE NEXUS_TEST_CPP_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_SOURCE_DIR}/tests/*.cpp")
    set_source_files_properties(${NEXUS_TEST_CPP_SOURCES} PROPERTIES
        COMPILE_OPTIONS "$<$<CONFIG:Release>:/UNDEBUG>")
endif()
