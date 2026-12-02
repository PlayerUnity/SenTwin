#pragma once

#include "LocalLightData.h"
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <type_traits>

namespace sentwin::scene {

template<class Data>
Data local_light_from_json(const nlohmann::json& source) {
    if (source.contains("data_version") &&
        (!source["data_version"].is_number_integer() || (source["data_version"] != 1 && source["data_version"] != 2)))
        throw std::runtime_error("Unsupported local light data version");
    const auto& color = source.at("color");
    if (!color.is_array() || color.size() != 3)
        throw std::runtime_error("Local light color must be a linear RGB triple");
    Data data;
    data.color = {color.at(0).get<float>(), color.at(1).get<float>(), color.at(2).get<float>()};
    data.intensity = source.at("intensity").get<float>();
    data.range = source.at("range").get<float>();
    if (source.value("data_version",1) == 2) {
        const auto& s=source.at("shadow");
        if(!s.at("cast_shadows").is_boolean() || !s.at("resolution").is_number_integer() ||
            (s.at("resolution")!=256 && s.at("resolution")!=512 && s.at("resolution")!=1024))
            throw std::runtime_error("Invalid local shadow field types");
        data.shadow={s.at("cast_shadows").get<bool>(),s.at("strength").get<float>(),
            s.at("depth_bias").get<float>(),s.at("normal_bias").get<float>(),s.at("resolution").get<std::uint32_t>()};
    }
    if constexpr (std::is_same_v<Data, SpotLightData>) {
        data.inner_spot_angle = source.at("inner_spot_angle").get<float>();
        data.outer_spot_angle = source.at("outer_spot_angle").get<float>();
    }
    if (!valid_local_light(data)) throw std::runtime_error("Invalid local light configuration");
    return data;
}

template<class Data>
nlohmann::json local_light_to_json(const Data& data) {
    if (!valid_local_light(data)) throw std::runtime_error("Invalid local light configuration");
    nlohmann::json result{{"type", std::is_same_v<Data, SpotLightData> ? "SpotLight" : "PointLight"},
        {"data_version", 2}, {"color", {data.color.x, data.color.y, data.color.z}},
        {"intensity", data.intensity}, {"range", data.range}};
    const auto& s=data.shadow;
    result["shadow"]={{"cast_shadows",s.cast_shadows},{"strength",s.strength},{"depth_bias",s.depth_bias},
        {"normal_bias",s.normal_bias},{"resolution",s.resolution}};
    if constexpr (std::is_same_v<Data, SpotLightData>) {
        result["inner_spot_angle"] = data.inner_spot_angle;
        result["outer_spot_angle"] = data.outer_spot_angle;
    }
    return result;
}

} // namespace sentwin::scene
