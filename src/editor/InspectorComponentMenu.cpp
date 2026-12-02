#include "InspectorComponentMenu.h"

#include <algorithm>
#include <cctype>

namespace sentwin::editor {
namespace {
std::string lowercase(std::string_view value) {
    std::string result(value);
    std::ranges::transform(result, result.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return result;
}
} // namespace

std::string component_constraint_reason(
    const ComponentConstraintResult& constraint) {
    switch (constraint.code) {
    case ComponentConstraintCode::Allowed: return {};
    case ComponentConstraintCode::AlreadyPresent: return "Already added";
    case ComponentConstraintCode::ComponentMissing: return "Component is missing";
    case ComponentConstraintCode::NotRegistered: return "Not registered";
    case ComponentConstraintCode::NotAddable: return "Required component";
    case ComponentConstraintCode::NotRemovable: return "Cannot be removed";
    case ComponentConstraintCode::MissingDependency: return "Missing dependency";
    case ComponentConstraintCode::Conflict: return "Conflicts with existing component";
    case ComponentConstraintCode::RequiredByOther: return "Required by another component";
    }
    return "Unavailable";
}

std::vector<InspectorComponentMenuEntry> build_inspector_component_menu(
    std::span<const ComponentType> existing_components,
    std::string_view search) {
    const std::string needle = lowercase(search);
    std::vector<InspectorComponentMenuEntry> result;
    for (const ComponentDescriptor& descriptor : component_descriptors()) {
        const std::string searchable = lowercase(
            std::string(descriptor.display_name) + " " +
            std::string(descriptor.category));
        if (!needle.empty() && searchable.find(needle) == std::string::npos)
            continue;
        const auto constraint = can_add_component(
            existing_components, descriptor.component_type);
        result.push_back({&descriptor, constraint,
            component_constraint_reason(constraint)});
    }
    std::ranges::sort(result, [](const auto& left, const auto& right) {
        if (left.descriptor->category != right.descriptor->category)
            return left.descriptor->category < right.descriptor->category;
        return left.descriptor->display_name < right.descriptor->display_name;
    });
    return result;
}

} // namespace sentwin::editor
