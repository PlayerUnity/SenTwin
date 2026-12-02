#pragma once
#include "ModelMaterialSlot.h"
#include <nlohmann/json.hpp>
#include <stdexcept>

inline nlohmann::json model_material_overrides_json(const ModelMaterialOverrides& values) {
    auto result=nlohmann::json::array();
    for(const auto& [slot,uuid]:values)
        result.push_back({{"slot_id",slot},{"material_ref",{{"uuid",uuid}}}});
    return result;
}
inline ModelMaterialOverrides read_model_material_overrides(const nlohmann::json& object) {
    ModelMaterialOverrides result;
    if(!object.contains("material_overrides"))return result;
    const auto& values=object.at("material_overrides");
    if(!values.is_array()||values.size()>65536)throw std::runtime_error("Invalid Model material overrides");
    for(const auto& value:values) {
        const auto slot=value.at("slot_id").get<std::string>();
        const auto uuid=value.at("material_ref").at("uuid").get<std::string>();
        if(!slot.starts_with("model-slot-v1 ")||slot.size()>65536||uuid.empty()||uuid.size()>1024||
            !result.emplace(slot,uuid).second)throw std::runtime_error("Invalid or duplicate Model material slot");
    }
    return result;
}
