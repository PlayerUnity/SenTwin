# Source-level integration contract; actual editing is additionally smoke-tested
# in NexusEditor. ImGui init calls set_contexts, which invalidates the old scope.
file(READ "${SOURCE_ROOT}/src/VulkanRenderer.cpp" renderer)
string(FIND "${renderer}" "imgui_layer_.init(" init_position)
string(FIND "${renderer}" "imgui_layer_.set_scene(&scene_, editor_scene_path)" bind_position)
string(FIND "${renderer}" "imgui_layer_.restore_editor_session()" restore_position)
if(init_position LESS 0 OR bind_position LESS 0 OR bind_position LESS init_position)
    message(FATAL_ERROR "Bind the authoring Scene AFTER ImGui ProjectContext initialization; otherwise startup clears SceneIdentity/Generation and disables edits.")
endif()
if(restore_position LESS bind_position)
    message(FATAL_ERROR "Restore saved object selection only after Scene binding.")
endif()
message(STATUS "Editor startup binds authoring Scene after ProjectContext initialization")
