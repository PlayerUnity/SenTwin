#include "BehaviorComponentDrawer.h"
#include "../runtime/RotatorBehavior.h"
#include "../runtime/ValidationBehaviors.h"
#include <imgui.h>
namespace sentwin::editor {
std::vector<InspectorPropertyEdit> draw_behavior_component_fields(const InspectorPropertyTarget& target,
    const sentwin::scene::BehaviorSnapshot& snapshot,const std::string& display_name,bool read_only) {
    std::vector<InspectorPropertyEdit> result;
    if (display_name.empty())
        ImGui::TextDisabled("Missing Behavior: %s",
            snapshot.behavior_type_id.value.empty()
                ? "Unassigned"
                : snapshot.behavior_type_id.value.c_str());
    else
        ImGui::Text("Type: %s",
            display_name.c_str());
    const bool rotator = snapshot.behavior_type_id.value ==
        sentwin::runtime::kRotatorBehaviorTypeId;
    const bool mover = snapshot.behavior_type_id.value ==
        sentwin::runtime::kMoverBehaviorTypeId;
    const bool spawner = snapshot.behavior_type_id.value ==
        sentwin::runtime::kSpawnerBehaviorTypeId;
    const auto property_value = [&](std::string_view id, auto fallback) {
        using Value = decltype(fallback);
        for (const auto& property : snapshot.serialized_properties)
            if (property.property_id == id)
                if (const auto* value = std::get_if<Value>(&property.value))
                    return *value;
        return fallback;
    };
    if (read_only) ImGui::BeginDisabled();

    bool enabled = snapshot.enabled;
    const bool enabled_edited = ImGui::Checkbox("Enabled", &enabled);
    result.push_back(capture_inspector_property_item(target,sentwin::scene::ComponentPropertyId::BehaviorEnabled,enabled,enabled_edited&&!read_only));
    if (rotator) {
        glm::vec3 angular_velocity(0.0f, 45.0f, 0.0f);
        bool use_local_space = true;
        for (const auto& property : snapshot.serialized_properties) {
            if (property.property_id ==
                    sentwin::runtime::kRotatorAngularVelocityProperty) {
                if (const auto* value =
                        std::get_if<glm::vec3>(&property.value))
                    angular_velocity = *value;
            } else if (property.property_id ==
                           sentwin::runtime::kRotatorUseLocalSpaceProperty) {
                if (const auto* value = std::get_if<bool>(&property.value))
                    use_local_space = *value;
            }
        }

        const bool velocity_edited = ImGui::DragFloat3(
            "Angular Velocity (deg/s)", &angular_velocity.x, 1.0f);
        result.push_back(capture_inspector_property_item(target,sentwin::scene::ComponentPropertyId::BehaviorAngularVelocity,angular_velocity,velocity_edited&&!read_only));

        const bool local_edited = ImGui::Checkbox(
            "Use Local Space", &use_local_space);
        result.push_back(capture_inspector_property_item(target,sentwin::scene::ComponentPropertyId::BehaviorUseLocalSpace,use_local_space,local_edited&&!read_only));
    } else if (mover) {
        float speed = property_value(
            sentwin::runtime::kMoverMoveSpeedProperty, 1.0f);
        glm::vec3 direction = property_value(
            sentwin::runtime::kMoverDirectionProperty,
            glm::vec3(0.0f, 0.0f, 1.0f));
        bool local = property_value(
            sentwin::runtime::kMoverLocalSpaceProperty, true);
        bool use_input = property_value(
            sentwin::runtime::kMoverUseInputAxisProperty, false);

        const bool speed_edited = ImGui::DragFloat(
            "Move Speed", &speed, 0.05f, 0.0f);
        result.push_back(capture_inspector_property_item(target,sentwin::scene::ComponentPropertyId::BehaviorMoveSpeed,speed,speed_edited&&!read_only));

        const bool direction_edited = ImGui::DragFloat3(
            "Direction", &direction.x, 0.05f);
        result.push_back(capture_inspector_property_item(target,sentwin::scene::ComponentPropertyId::BehaviorDirection,direction,direction_edited&&!read_only));

        const bool local_edited = ImGui::Checkbox("Local Space", &local);
        result.push_back(capture_inspector_property_item(target,sentwin::scene::ComponentPropertyId::BehaviorMoverLocalSpace,local,local_edited&&!read_only));

        const bool input_edited = ImGui::Checkbox(
            "Use Input Axis (WASD)", &use_input);
        result.push_back(capture_inspector_property_item(target,sentwin::scene::ComponentPropertyId::BehaviorUseInputAxis,use_input,input_edited&&!read_only));
    } else if (spawner) {
        bool on_start = property_value(
            sentwin::runtime::kSpawnerSpawnOnStartProperty, true);
        float interval = property_value(
            sentwin::runtime::kSpawnerSpawnIntervalProperty, 1.0f);
        std::int32_t maximum = property_value(
            sentwin::runtime::kSpawnerMaxCountProperty, std::int32_t{10});

        const bool start_edited = ImGui::Checkbox("Spawn On Start", &on_start);
        result.push_back(capture_inspector_property_item(target,sentwin::scene::ComponentPropertyId::BehaviorSpawnOnStart,on_start,start_edited&&!read_only));

        const bool interval_edited = ImGui::DragFloat(
            "Spawn Interval", &interval, 0.05f, 0.001f);
        result.push_back(capture_inspector_property_item(target,sentwin::scene::ComponentPropertyId::BehaviorSpawnInterval,interval,interval_edited&&!read_only));

        const bool max_edited = ImGui::DragInt(
            "Max Count", &maximum, 1.0f, 0);
        result.push_back(capture_inspector_property_item(target,sentwin::scene::ComponentPropertyId::BehaviorMaxCount,maximum,max_edited&&!read_only));
    } else {
        ImGui::TextDisabled(
            "Behavior properties are unavailable for this type.");
    }

    if(read_only)ImGui::EndDisabled();
    return result;
}
}
