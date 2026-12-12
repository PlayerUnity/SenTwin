#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <stdexcept>
#include <nlohmann/json.hpp>

namespace sentwin::scene {
enum class ToneMapping : std::uint32_t { LegacyClamp = 0, FilmicFit = 1 };
enum class EnvironmentBackground : std::uint32_t { Procedural = 0, Environment = 1, Black = 2 };
struct EnvironmentLightingSettings {
    std::string environment_uuid;
    float intensity = 1.0f;
    float rotation_degrees = 0.0f; // right-handed world +Y, inverse rotation at lookup
    EnvironmentBackground background = EnvironmentBackground::Procedural;
    bool procedural_sky_lighting = false;
    bool operator==(const EnvironmentLightingSettings&) const = default;
};
inline bool valid_environment_settings(const EnvironmentLightingSettings& s) noexcept {
    return s.environment_uuid.size()<=128 && std::isfinite(s.intensity) && s.intensity>=0 && s.intensity<=65504 &&
        std::isfinite(s.rotation_degrees) && s.rotation_degrees>=-360 && s.rotation_degrees<=360 &&
        s.background<=EnvironmentBackground::Black;
}
// Scene authoring data; no GPU or Editor ownership. EV is compensation, not lux.
struct ViewDisplaySettings {
    ToneMapping tone_mapping = ToneMapping::LegacyClamp;
    float exposure_ev = 0.0f;
    EnvironmentLightingSettings environment;
    bool operator==(const ViewDisplaySettings&) const = default;
};
inline bool valid_display_settings(const ViewDisplaySettings& s) noexcept {
    return (s.tone_mapping == ToneMapping::LegacyClamp || s.tone_mapping == ToneMapping::FilmicFit)
        && std::isfinite(s.exposure_ev) && s.exposure_ev >= -16 && s.exposure_ev <= 16 && valid_environment_settings(s.environment);
}
inline float exposure_multiplier(float ev) noexcept {
    return std::exp2(std::isfinite(ev) ? std::clamp(ev, -16.0f, 16.0f) : 0.0f);
}
inline float display_transform(float radiance, const ViewDisplaySettings& s) noexcept {
    const float x = (std::isfinite(radiance) ? std::clamp(radiance, 0.0f, 65504.0f) : 0.0f)
        * exposure_multiplier(s.exposure_ev);
    if (s.tone_mapping != ToneMapping::FilmicFit) return std::min(x, 1.0f);
    // Krzysztof Narkowicz, "ACES Filmic Tone Mapping Curve" (2016).
    // Rescale the rational polynomial for large x; no FP32 square overflow.
    if (x > 1.0f) { const float y = 1 / x; return std::clamp((2.51f+.03f*y)/(2.43f+.59f*y+.14f*y*y),0.0f,1.0f); }
    return std::clamp(x*(2.51f*x+.03f)/(x*(2.43f*x+.59f)+.14f),0.0f,1.0f);
}
inline nlohmann::json display_settings_json(const ViewDisplaySettings& s) {
    if (!valid_display_settings(s)) throw std::runtime_error("Invalid Scene display settings");
    nlohmann::json environment{{"version",1},{"environment_uuid",s.environment.environment_uuid},
        {"intensity",s.environment.intensity},{"rotation_degrees",s.environment.rotation_degrees},
        {"background",static_cast<uint32_t>(s.environment.background)}};
    if (s.environment.procedural_sky_lighting) environment["procedural_sky_lighting"] = true;
    return {{"version",2},{"tone_mapping", s.tone_mapping == ToneMapping::FilmicFit ? "FilmicFit" : "LegacyClamp"},{"exposure_ev",s.exposure_ev},
        {"environment",std::move(environment)}};
}
inline ViewDisplaySettings read_display_settings(const nlohmann::json& root) {
    if (!root.contains("display_settings")) return {}; // old Scene: preserve display
    const auto& j = root.at("display_settings");
    if (!j.is_object() || (j.at("version") != 1 && j.at("version") != 2)) throw std::runtime_error("Unsupported Scene display settings version");
    const auto mode = j.at("tone_mapping").get<std::string>();
    if (mode != "LegacyClamp" && mode != "FilmicFit") throw std::runtime_error("Unsupported Scene tone mapping");
    ViewDisplaySettings s{mode == "FilmicFit" ? ToneMapping::FilmicFit : ToneMapping::LegacyClamp, j.at("exposure_ev").get<float>()};
    if(j.at("version")==2) {
        const auto& env=j.at("environment");if(env.at("version")!=1)throw std::runtime_error("Unsupported Scene environment settings version");
        s.environment={env.at("environment_uuid"),env.at("intensity"),env.at("rotation_degrees"),static_cast<EnvironmentBackground>(env.at("background").get<uint32_t>())};
        s.environment.procedural_sky_lighting = env.value("procedural_sky_lighting", false);
    }
    if (!valid_display_settings(s)) throw std::runtime_error("Invalid Scene exposure EV (expected finite -16..16)");
    return s;
}
}
