cmake_minimum_required(VERSION 3.24)

project(NexusEngine LANGUAGES CXX)

include(CTest)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Vulkan REQUIRED)
find_package(glfw3 CONFIG REQUIRED)
find_package(glm CONFIG REQUIRED)
find_package(spdlog CONFIG REQUIRED)
find_package(imgui CONFIG REQUIRED)
find_package(imguizmo CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)
find_package(assimp CONFIG REQUIRED)
find_package(meshoptimizer CONFIG REQUIRED)
find_package(Threads REQUIRED)
find_path(STB_INCLUDE_DIR stb_image.h REQUIRED)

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
    "${SHADER_SOURCE_DIR}/mesh.vert"
    "${SHADER_SOURCE_DIR}/mesh.frag"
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
    src/core/RuntimePaths.h
    src/Camera.h
    src/Camera.cpp
)

set(NEXUS_EDITOR_SOURCES
    src/editor/EditorSelection.h
    src/editor/EditorSelection.cpp
    src/editor/EditorCamera.h
    src/editor/EditorCamera.cpp
    src/editor/EditorConsole.h
    src/editor/EditorConsole.cpp
    src/editor/EditorProjectPanel.h
    src/editor/EditorProjectPanel.cpp
    src/editor/ModelImportJob.h
    src/editor/ModelImportJob.cpp
    src/editor/ModelDeleteJob.h
    src/editor/ModelDeleteJob.cpp
    src/editor/EditorLayer.h
    src/editor/EditorLayer.cpp
    src/editor/EditorInspectorModel.h
    src/editor/EditorInspectorModel.cpp
    src/editor/EditorTransformEditTransaction.h
    src/editor/EditorTransformEditTransaction.cpp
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
    src/editor/ImGuiLayer.h
    src/editor/ImGuiLayer.cpp
    src/editor/ProjectDirectoryCache.h
    src/editor/ProjectDirectoryCache.cpp
    src/editor/ProjectAssetEventQueue.h
    src/editor/ProjectAssetEventQueue.cpp
)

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

set(NEXUS_SCENE_SOURCES
    src/scene/GameObjectId.h
    src/scene/GameObjectId.cpp
    src/scene/Component.h
    src/scene/GameObject.h
    src/scene/GameObject.cpp
    src/scene/TransformComponent.h
    src/scene/TransformComponent.cpp
    src/scene/GameObjectHierarchy.h
    src/scene/GameObjectHierarchy.cpp
    src/scene/GameObjectContainer.h
    src/scene/GameObjectContainer.cpp
    src/scene/ModelComponent.h
    src/scene/ModelComponent.cpp
    src/scene/MeshRendererComponent.h
    src/scene/MeshRendererComponent.cpp
    src/scene/CameraComponent.h
    src/scene/CameraComponent.cpp
    src/scene/DirectionalLightComponent.h
    src/scene/DirectionalLightComponent.cpp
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
    src/VulkanBufferUtils.h
    src/VulkanBufferUtils.cpp
    src/PrimitiveMeshFactory.h
    src/PrimitiveMeshFactory.cpp
    src/VulkanMesh.h
    src/VulkanMesh.cpp
    src/VulkanRenderer.h
    src/VulkanRenderer.cpp
)

set(NEXUS_PLATFORM_SOURCES
    src/platform/window/IWindow.h
    src/platform/window/GlfwWindow.h
    src/platform/window/GlfwWindow.cpp
)

if(WIN32)
    file(TO_NATIVE_PATH
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/editor/icons/nexus.ico"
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

add_executable(NexusEditor
    src/main.cpp
    ${NEXUS_CORE_SOURCES}
    ${NEXUS_EDITOR_SOURCES}
    ${NEXUS_ASSET_SOURCES}
    ${NEXUS_SCENE_SOURCES}
    ${NEXUS_VULKAN_SOURCES}
    ${NEXUS_PLATFORM_SOURCES}
    ${NEXUS_RHI_SOURCES}
)

target_link_libraries(NexusEditor
    PRIVATE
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
    target_link_libraries(NexusEditor PRIVATE comdlg32 shell32)
endif()

add_dependencies(NexusEditor CompileShaders)

target_compile_definitions(NexusEditor
    PRIVATE
        NEXUS_DEVELOPMENT_ROOT="${CMAKE_SOURCE_DIR}"
        NEXUS_DEVELOPMENT_SHADER_DIR="${SHADER_BINARY_DIR}"
)

set_property(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    PROPERTY VS_STARTUP_PROJECT NexusEditor)
set_property(TARGET NexusEditor
    PROPERTY VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")

# Portable Windows distribution. The installed editor resolves all writable
# and read-only runtime paths relative to NexusEditor.exe.
if(MSVC)
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION ".")
    include(InstallRequiredSystemLibraries)
endif()

install(TARGETS NexusEditor
    RUNTIME DESTINATION .
)
install(DIRECTORY "$<TARGET_FILE_DIR:NexusEditor>/"
    DESTINATION .
    FILES_MATCHING PATTERN "*.dll"
)
install(DIRECTORY "${SHADER_BINARY_DIR}/"
    DESTINATION shaders
    FILES_MATCHING PATTERN "*.spv"
)
install(DIRECTORY "${CMAKE_SOURCE_DIR}/assets/"
    DESTINATION assets
)
install(FILES "${CMAKE_SOURCE_DIR}/packaging/README-Windows.txt"
    DESTINATION .
)

set(CPACK_GENERATOR "ZIP")
set(CPACK_PACKAGE_NAME "NexusEditor")
set(CPACK_PACKAGE_VERSION "0.1.0")
set(CPACK_PACKAGE_FILE_NAME
    "NexusEditor-${CPACK_PACKAGE_VERSION}-windows-x64")
set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY ON)
include(CPack)

if(BUILD_TESTING)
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

    add_executable(NexusEditorSelectionTests
        tests/editor/EditorSelectionTests.cpp
        src/editor/EditorSelection.cpp
        src/scene/GameObjectId.cpp
    )
    add_test(
        NAME NexusEditorSelectionTests
        COMMAND NexusEditorSelectionTests)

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
        src/editor/EditorSceneDocumentState.cpp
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
        src/assets/registry/AssetRegistryEntry.cpp
        src/assets/registry/AssetRegistry.cpp
        src/assets/registry/AssetRegistryScanner.cpp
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

    add_executable(NexusProjectDirectoryCacheTests
        tests/editor/ProjectDirectoryCacheTests.cpp
        src/editor/ProjectDirectoryCache.cpp
    )
    target_link_libraries(
        NexusProjectDirectoryCacheTests PRIVATE Threads::Threads)
    add_test(
        NAME NexusProjectDirectoryCacheTests
        COMMAND NexusProjectDirectoryCacheTests)

    add_executable(NexusProjectAssetEventQueueTests
        tests/editor/ProjectAssetEventQueueTests.cpp
        src/editor/ProjectAssetEventQueue.cpp
    )
    add_test(
        NAME NexusProjectAssetEventQueueTests
        COMMAND NexusProjectAssetEventQueueTests)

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
endif()
