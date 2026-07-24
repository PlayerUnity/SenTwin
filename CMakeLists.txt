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
    src/Camera.h
    src/Camera.cpp
)

set(NEXUS_EDITOR_SOURCES
    src/editor/EditorCamera.h
    src/editor/EditorCamera.cpp
    src/editor/EditorConsole.h
    src/editor/EditorConsole.cpp
    src/editor/EditorProjectPanel.h
    src/editor/EditorProjectPanel.cpp
    src/editor/ModelImportJob.h
    src/editor/ModelImportJob.cpp
    src/editor/EditorLayer.h
    src/editor/EditorLayer.cpp
    src/editor/ImGuiLayer.h
    src/editor/ImGuiLayer.cpp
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
    src/assets/AssetUuid.h
    src/assets/AssetUuid.cpp
    src/assets/MaterialAsset.h
    src/assets/MaterialAssetSerializer.h
    src/assets/MaterialAssetSerializer.cpp
)

set(NEXUS_SCENE_SOURCES
    src/scene/CameraObject.h
    src/scene/CameraObject.cpp
    src/scene/LightObject.h
    src/scene/ModelInstance.h
    src/scene/ModelInstance.cpp
    src/scene/Material.h
    src/scene/MeshAsset.h
    src/scene/MeshAsset.cpp
    src/scene/RenderObject.h
    src/scene/Scene.h
    src/scene/Scene.cpp
    src/scene/Transform.h
    src/scene/Transform.cpp
    src/scene/Frustum.h
    src/scene/Frustum.cpp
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
    src/rhi/vulkan/GpuUploadQueue.h
    src/rhi/vulkan/GpuUploadQueue.cpp
    src/rhi/vulkan/GpuMesh.h
    src/rhi/vulkan/GpuMesh.cpp
    src/rhi/vulkan/GpuTexture.h
    src/rhi/vulkan/GpuTexture.cpp
    src/rhi/vulkan/VulkanHiZPyramid.h
    src/rhi/vulkan/VulkanHiZPyramid.cpp
)

add_library(NexusAssimpImporter STATIC
    src/assets/import/AssimpMeshImporter.h
    src/assets/import/AssimpMeshImporter.cpp
    src/assets/import/ModelImportService.h
    src/assets/import/ModelImportService.cpp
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
    target_link_libraries(NexusEditor PRIVATE comdlg32)
endif()

add_dependencies(NexusEditor CompileShaders)

target_compile_definitions(NexusEditor
    PRIVATE
        NEXUS_SHADER_DIR="${SHADER_BINARY_DIR}"
)

if(BUILD_TESTING)
    add_executable(NexusModelInstanceTests
        tests/scene/ModelInstanceTests.cpp
        src/scene/ModelInstance.cpp
        src/scene/Transform.cpp
        src/scene/Frustum.cpp
        src/assets/core/AssetBounds.cpp
        src/assets/model/MeshVertexStreams.cpp
        src/assets/model/ModelMeshAsset.cpp
        src/assets/model/ModelAsset.cpp
        src/assets/material/CpuMaterialAsset.cpp
        src/rhi/vulkan/GpuBuffer.cpp
        src/rhi/vulkan/GpuUploadQueue.cpp
        src/rhi/vulkan/GpuMesh.cpp
        src/VulkanBufferUtils.cpp
        src/core/Log.cpp
    )
    target_link_libraries(NexusModelInstanceTests PRIVATE
        Vulkan::Vulkan glm::glm spdlog::spdlog)
    add_test(NAME NexusModelInstanceTests COMMAND NexusModelInstanceTests)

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

    add_executable(NexusModelArtifactTests
        tests/assets/ModelArtifactTests.cpp
        src/assets/artifact/ArtifactHeader.cpp
        src/assets/artifact/ModelArtifact.cpp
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
endif()
