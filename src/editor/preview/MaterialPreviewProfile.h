#pragma once
#include "AssetPreviewTypes.h"
#include "../../scene/ViewDisplaySettings.h"
#include "../../assets/environment/PreviewEnvironmentProfile.h"

namespace sentwin::editor::preview {
// Immutable built-in C=.18 environment and fixed display recipe. Bump the
// environment version when the generated textures or integration change.
inline constexpr uint64_t material_preview_environment_generation=assets::kPreviewEnvironmentGeneration;
inline constexpr scene::ToneMapping material_preview_tone_mapping=scene::ToneMapping::FilmicFit;
inline constexpr float material_preview_exposure_ev=0;
inline uint64_t material_preview_profile_generation(uint64_t environment=material_preview_environment_generation,
    scene::ToneMapping tone=material_preview_tone_mapping,float ev=material_preview_exposure_ev) {
    uint64_t value=0x49424c020002ull; // surface strengths now affect the shared GPU recipe
    const auto add=[&](uint64_t part){value^=part+0x9e3779b97f4a7c15ull+(value<<6)+(value>>2);};
    add(environment);add(static_cast<uint32_t>(tone));add(std::hash<float>{}(ev));return value;
}
}
