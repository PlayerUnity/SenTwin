#pragma once
#include "LocalShadowSettings.h"
#include "ComponentProperty.h"

namespace sentwin::scene {
inline int local_shadow_field(ComponentPropertyId id) noexcept {
    using I=ComponentPropertyId;
    switch(id) {
    case I::PointLightCastShadows:case I::SpotLightCastShadows:return 0;
    case I::PointLightShadowStrength:case I::SpotLightShadowStrength:return 1;
    case I::PointLightShadowBias:case I::SpotLightShadowBias:return 2;
    case I::PointLightShadowNormalBias:case I::SpotLightShadowNormalBias:return 3;
    case I::PointLightShadowResolution:case I::SpotLightShadowResolution:return 4;
    default:return -1;
    }
}
inline ComponentPropertyValue read_local_shadow(const LocalShadowSettings& s,ComponentPropertyId id) {
    switch(local_shadow_field(id)) {
    case 0:return s.cast_shadows;case 1:return s.strength;case 2:return s.depth_bias;
    case 3:return s.normal_bias;default:return s.resolution;
    }
}
inline bool set_local_shadow(LocalShadowSettings& target,ComponentPropertyId id,const ComponentPropertyValue& value) {
    auto s=target;
    switch(local_shadow_field(id)) {
    case 0:if(auto p=std::get_if<bool>(&value))s.cast_shadows=*p;else return false;break;
    case 1:case 2:case 3: {
        auto p=std::get_if<float>(&value);if(!p)return false;
        if(local_shadow_field(id)==1)s.strength=*p;else if(local_shadow_field(id)==2)s.depth_bias=*p;else s.normal_bias=*p;break;
    }
    case 4:if(auto p=std::get_if<std::uint32_t>(&value))s.resolution=*p;else return false;break;
    default:return false;
    }
    if(!valid_local_shadow(s))return false;target=s;return true;
}
}
