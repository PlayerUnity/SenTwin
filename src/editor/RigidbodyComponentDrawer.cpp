#include "RigidbodyComponentDrawer.h"
#include <imgui.h>

namespace sentwin::editor {
std::array<InspectorPropertyEdit,14> draw_rigidbody_component_fields(
    const InspectorPropertyTarget& target,RigidbodyDrawerData data) {
    using namespace sentwin::scene;
    std::array<InspectorPropertyEdit,14> edits;size_t index=0;
    ImGui::PushID("Rigidbody");
    const auto boolean=[&](const char* label,ComponentPropertyId id,bool value) {
        const bool changed=ImGui::Checkbox(label,&value);edits[index++]=capture_inspector_property_item(target,id,value,changed);
    };
    const auto scalar=[&](const char* label,ComponentPropertyId id,float value,float minimum,float maximum) {
        const bool changed=ImGui::DragFloat(label,&value,.01f,minimum,maximum);edits[index++]=capture_inspector_property_item(target,id,value,changed);
    };
    const auto vector=[&](const char* label,ComponentPropertyId id,glm::vec3 value) {
        float values[3]{value.x,value.y,value.z};const bool changed=ImGui::DragFloat3(label,values,.01f);
        edits[index++]=capture_inspector_property_item(target,id,glm::vec3(values[0],values[1],values[2]),changed);
    };
    const auto enumeration=[&](const char* label,ComponentPropertyId id,ComponentPropertyEnumValue value,const char* options) {
        int selected=value.value;const bool changed=ImGui::Combo(label,&selected,options);value.value=selected;
        edits[index++]=capture_inspector_property_item(target,id,value,changed,true);
    };
    boolean("Enabled",ComponentPropertyId::RigidbodyEnabled,data.enabled);
    enumeration("Motion Type",ComponentPropertyId::RigidbodyMotionType,data.motion,"Dynamic\0Kinematic\0");
    scalar("Mass (kg)",ComponentPropertyId::RigidbodyMass,data.mass,.001f,1000000.f);
    boolean("Use Gravity",ComponentPropertyId::RigidbodyUseGravity,data.use_gravity);
    scalar("Linear Damping",ComponentPropertyId::RigidbodyLinearDamping,data.linear_damping,0.f,1000.f);
    scalar("Angular Damping",ComponentPropertyId::RigidbodyAngularDamping,data.angular_damping,0.f,1000.f);
    vector("Initial Linear Velocity (m/s)",ComponentPropertyId::RigidbodyInitialLinearVelocity,data.initial_linear_velocity);
    vector("Initial Angular Velocity (rad/s)",ComponentPropertyId::RigidbodyInitialAngularVelocity,data.initial_angular_velocity);
    boolean("Freeze Rotation",ComponentPropertyId::RigidbodyFreezeRotation,data.freeze_rotation);
    boolean("Allow Sleep",ComponentPropertyId::RigidbodyAllowSleep,data.allow_sleep);
    ImGui::TextDisabled("Is Sleeping: %s",data.is_sleeping?"Yes":"No");
    enumeration("Interpolation",ComponentPropertyId::RigidbodyInterpolation,data.interpolation,"None\0Interpolate\0");
    enumeration("Collision Detection",ComponentPropertyId::RigidbodyCollisionDetection,data.collision,"Discrete\0Continuous\0");
    scalar("Max Linear Velocity (m/s)",ComponentPropertyId::RigidbodyMaxLinearVelocity,data.max_linear_velocity,.001f,100000.f);
    scalar("Max Angular Velocity (rad/s)",ComponentPropertyId::RigidbodyMaxAngularVelocity,data.max_angular_velocity,.001f,100000.f);
    if(!data.has_collider)ImGui::TextDisabled("No Collider: this Rigidbody does not participate in physics yet.");
    ImGui::PopID();return edits;
}
}
