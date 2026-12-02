#include "RuntimeLocalLight.h"
#include "../scene/ComponentPropertyId.h"
#include "../scene/LocalShadowProperties.h"

namespace sentwin::runtime {
bool local_light_property(ComponentType type, scene::ComponentPropertyId property) noexcept {
    using Id=scene::ComponentPropertyId;
    if(scene::local_shadow_field(property)>=0) {
        const auto bits=static_cast<std::uint32_t>(property)>>16;
        return (type==ComponentType::PointLight&&bits==0x11)||(type==ComponentType::SpotLight&&bits==0x12);
    }
    return type==ComponentType::PointLight ? property==Id::PointLightColor || property==Id::PointLightIntensity || property==Id::PointLightRange :
        type==ComponentType::SpotLight && (property==Id::SpotLightColor || property==Id::SpotLightIntensity ||
            property==Id::SpotLightRange || property==Id::SpotLightAngles);
}
bool preview_local_light_property(RuntimeLocalLightState& state, scene::ComponentPropertyId property,
    const scene::ComponentPropertyValue& value) {
    using Id=scene::ComponentPropertyId;
    if (!local_light_property(state.identity.type,property)) return false;
    auto data=state.data;
    if(scene::local_shadow_field(property)>=0) {
        if(!scene::set_local_shadow(data.shadow,property,value))return false;
    } else if (property==Id::PointLightColor || property==Id::SpotLightColor) {
        const auto* color=std::get_if<glm::vec3>(&value); if(!color)return false; data.color=*color;
    } else if (property==Id::SpotLightAngles) {
        const auto* angles=std::get_if<glm::vec2>(&value); if(!angles)return false;
        data.inner_spot_angle=angles->x; data.outer_spot_angle=angles->y;
    } else {
        const auto* number=std::get_if<float>(&value); if(!number)return false;
        if(property==Id::PointLightIntensity || property==Id::SpotLightIntensity)data.intensity=*number;
        else data.range=*number;
    }
    if (state.identity.type==ComponentType::SpotLight ? !scene::valid_local_light(data) :
        !scene::valid_local_light(scene::PointLightData{data.color,data.intensity,data.range,data.shadow})) return false;
    state.data=data;
    return true;
}
}
