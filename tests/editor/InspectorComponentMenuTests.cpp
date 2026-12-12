#include "../../src/editor/EditorShortcutRouting.h"
#include "../../src/editor/InspectorComponentMenu.h"

#include <array>
#include <iostream>

namespace {
bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}
const sentwin::editor::InspectorComponentMenuEntry* find_entry(
    const std::vector<sentwin::editor::InspectorComponentMenuEntry>& entries,
    ComponentType type) {
    for (const auto& entry : entries)
        if (entry.descriptor && entry.descriptor->component_type == type)
            return &entry;
    return nullptr;
}
} // namespace

int main() {
    using namespace sentwin::editor;
    bool passed = true;
    constexpr std::array existing{
        ComponentType::Transform, ComponentType::Camera};
    const auto entries = build_inspector_component_menu(existing, {});

    const auto* transform = find_entry(entries, ComponentType::Transform);
    const auto* camera = find_entry(entries, ComponentType::Camera);
    const auto* light = find_entry(entries, ComponentType::DirectionalLight);
    passed &= require(transform && !transform->enabled() &&
        transform->unavailable_reason == "Required component",
        "Transform must show a required-component reason");
    passed &= require(camera && !camera->enabled() &&
        camera->unavailable_reason == "Already added",
        "Existing components must show an already-added reason");
    passed &= require(light && light->enabled(),
        "An eligible component must remain enabled");

    const auto search = build_inspector_component_menu(existing, "light");
    passed &= require(search.size() == 3 && find_entry(search, ComponentType::DirectionalLight) &&
        find_entry(search, ComponentType::PointLight) && find_entry(search, ComponentType::SpotLight),
        "Light search must return directional, point and spot lights");
    const auto category = build_inspector_component_menu(existing, "rendering");
    passed &= require(category.size() == 3,
        "Search must include descriptor categories");
    passed &= require(!should_route_scene_shortcuts(true, false, false, true),
        "An open component popup must own keyboard shortcuts");
    passed &= require(should_route_scene_shortcuts(true, false, false, false),
        "Scene shortcuts must resume after the popup closes");
    return passed ? 0 : 1;
}
