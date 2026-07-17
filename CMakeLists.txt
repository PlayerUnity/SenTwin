cmake_minimum_required(VERSION 3.24)

project(NexusEngine LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Vulkan REQUIRED)
find_package(glfw3 CONFIG REQUIRED)
find_package(glm CONFIG REQUIRED)
find_package(spdlog CONFIG REQUIRED)
find_package(imgui CONFIG REQUIRED)
find_package(imguizmo CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)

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
    src/editor/EditorLayer.h
    src/editor/EditorLayer.cpp
    src/editor/ImGuiLayer.h
    src/editor/ImGuiLayer.cpp
)

set(NEXUS_ASSET_SOURCES
    src/assets/AssetHandle.h
    src/assets/AssetManager.h
    src/assets/AssetManager.cpp
    src/assets/AssetUuid.h
    src/assets/AssetUuid.cpp
    src/assets/MaterialAsset.h
)

set(NEXUS_SCENE_SOURCES
    src/scene/CameraObject.h
    src/scene/CameraObject.cpp
    src/scene/LightObject.h
    src/scene/Material.h
    src/scene/MeshAsset.h
    src/scene/MeshAsset.cpp
    src/scene/RenderObject.h
    src/scene/Scene.h
    src/scene/Scene.cpp
    src/scene/Transform.h
    src/scene/Transform.cpp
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

set(NEXUS_RHI_SOURCES
    src/rhi/RhiRenderer.h
    src/rhi/null/NullRhiRenderer.h
    src/rhi/null/NullRhiRenderer.cpp
    src/rhi/vulkan/VulkanRhiRenderer.h
    src/rhi/vulkan/VulkanRhiRenderer.cpp
)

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
)

add_dependencies(NexusEditor CompileShaders)

target_compile_definitions(NexusEditor
    PRIVATE
        NEXUS_SHADER_DIR="${SHADER_BINARY_DIR}"
)
