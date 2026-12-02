#pragma once

#include "ComponentDescriptorRegistry.h"

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sentwin::editor {

struct InspectorComponentMenuEntry {
    const ComponentDescriptor* descriptor = nullptr;
    ComponentConstraintResult constraint;
    std::string unavailable_reason;

    bool enabled() const noexcept { return constraint.allowed(); }
};

std::vector<InspectorComponentMenuEntry> build_inspector_component_menu(
    std::span<const ComponentType> existing_components,
    std::string_view search);
std::string component_constraint_reason(
    const ComponentConstraintResult& constraint);

} // namespace sentwin::editor
