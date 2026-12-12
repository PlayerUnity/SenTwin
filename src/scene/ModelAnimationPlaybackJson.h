#pragma once

#include "ModelAnimationPlayback.h"
#include <nlohmann/json.hpp>

namespace sentwin::scene {

inline ModelAnimationPlayback read_model_animation_playback(const nlohmann::json& value) {
    ModelAnimationPlayback playback{{value.at("clip").get<std::string>()}, value.at("autoplay").get<bool>(),
        value.at("loop").get<bool>(), value.at("offset_seconds").get<double>(), value.at("speed").get<double>()};
    if (!playback.valid()) throw std::runtime_error("Invalid Model Prefab animation playback settings");
    return playback;
}

inline nlohmann::json write_model_animation_playback(const ModelAnimationPlayback& playback) {
    return {{"clip", playback.clip.uuid}, {"autoplay", playback.autoplay}, {"loop", playback.loop},
        {"offset_seconds", playback.offset_seconds}, {"speed", playback.speed}};
}

} // namespace sentwin::scene
