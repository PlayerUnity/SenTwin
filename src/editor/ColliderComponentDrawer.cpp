#include "ColliderComponentDrawer.h"
#include <imgui.h>

namespace sentwin::editor {
std::array<InspectorPropertyEdit,7> draw_collider_component_fields(
    const InspectorPropertyTarget& target,ColliderDrawerData data) {
    using namespace sentwin::scene;
    const bool box=target.component==ComponentType::BoxCollider;
    std::array<InspectorPropertyEdit,7> edits;size_t index=0;
    ImGui::PushID(box?"BoxCollider":"SphereCollider");
    const auto boolean=[&](const char* label,ComponentPropertyId id,bool value) {
        const bool changed=ImGui::Checkbox(label,&value);
        edits[index++]=capture_inspector_property_item(target,id,value,changed);
    };
    const auto vector=[&](const char* label,ComponentPropertyId id,glm::vec3 value,float minimum) {
        float values[3]{value.x,value.y,value.z};
        const bool changed=ImGui::DragFloat3(label,values,.01f,minimum,100000.f);
        edits[index++]=capture_inspector_property_item(target,id,glm::vec3(values[0],values[1],values[2]),changed);
    };
    boolean("Enabled",box?ComponentPropertyId::BoxColliderEnabled:ComponentPropertyId::SphereColliderEnabled,data.enabled);
    vector("Center (m)",box?ComponentPropertyId::BoxColliderCenter:ComponentPropertyId::SphereColliderCenter,data.center,-100000.f);
    if(ImGui::IsItemHovered())ImGui::SetTooltip("Center is expressed in Collider local space.");
    boolean("Is Trigger",box?ComponentPropertyId::BoxColliderIsTrigger:ComponentPropertyId::SphereColliderIsTrigger,data.is_trigger);
    // Layer stays in the GameObject header; do not expose the legacy Collider-local layer.
    boolean("Contact Enabled",box?ComponentPropertyId::BoxColliderContactEnabled:ComponentPropertyId::SphereColliderContactEnabled,data.contact_enabled);
    const auto material=[&](const char* label,ComponentPropertyId id,float value) {
        const bool changed=ImGui::DragFloat(label,&value,.01f,0.f,1.f);
        edits[index++]=capture_inspector_property_item(target,id,value,changed);
    };
    material("Friction",box?ComponentPropertyId::BoxColliderFriction:ComponentPropertyId::SphereColliderFriction,data.friction);
    material("Bounciness",box?ComponentPropertyId::BoxColliderRestitution:ComponentPropertyId::SphereColliderRestitution,data.restitution);
    if(box)vector("Size (m)",ComponentPropertyId::BoxColliderSize,data.size,data.minimum_extent);
    else {
        const bool changed=ImGui::DragFloat("Radius (m)",&data.radius,.01f,data.minimum_extent,100000.f);
        edits[index++]=capture_inspector_property_item(target,ComponentPropertyId::SphereColliderRadius,data.radius,changed);
        if(ImGui::IsItemHovered())ImGui::SetTooltip("Non-uniform scale uses the largest absolute World Scale axis.");
    }
    ImGui::TextDisabled("1 Unit = 1 Meter. Collider data only; no body is created in Edit Mode.");
    ImGui::PopID();return edits;
}
}
