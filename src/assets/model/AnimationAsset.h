#pragma once

#include "SkeletonAsset.h"
#include <glm/gtc/quaternion.hpp>

namespace sentwin::assets {

inline constexpr std::size_t kModelClipLimit = 32;
inline constexpr std::size_t kModelClipKeyLimit = 65536;
inline constexpr std::size_t kModelAnimationKeyLimit = 2 * kModelClipKeyLimit;

template<class T> struct AnimationKey {
    double seconds = 0;
    T value;
};

struct AnimationTrack {
    std::string bone;
    std::vector<AnimationKey<glm::vec3>> translations;
    std::vector<AnimationKey<glm::quat>> rotations;
    std::vector<AnimationKey<glm::vec3>> scales;
};

struct AnimationAsset {
    AssetHandle handle;
    std::string name;
    AssetHandle model, prefab, skeleton;
    double duration = 0;
    std::vector<AnimationTrack> tracks;

    std::size_t key_count() const {
        std::size_t result = 0;
        for (const auto& track : tracks)
            result += track.translations.size() + track.rotations.size() + track.scales.size();
        return result;
    }

    bool validate(std::string* error = nullptr) const {
        const auto reject = [&](const char* why) { if (error) *error = why; return false; };
        if (!handle.valid() || !model.valid() || !prefab.valid() || !skeleton.valid() ||
            std::set<std::string_view>{handle.uuid, model.uuid, prefab.uuid, skeleton.uuid}.size() != 4 ||
            !std::isfinite(duration) || duration <= 0 || duration > 86400 ||
            tracks.empty() || tracks.size() > kSkinBoneLimit)
            return reject("Invalid animation Clip ownership, duration or track count");
        const auto finite = [](const glm::vec3& v) {
            return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
        };
        std::size_t count = 0;
        const auto valid_keys = [&](const auto& keys, const auto& valid_value) {
            double previous = -1;
            for (const auto& key : keys) {
                if (++count > kModelClipKeyLimit || !std::isfinite(key.seconds) || key.seconds < 0 ||
                    key.seconds <= previous || key.seconds > duration || !valid_value(key.value)) return false;
                previous = key.seconds;
            }
            return true;
        };
        std::string_view previous_bone;
        for (const auto& track : tracks) {
            if (track.bone <= previous_bone || (track.translations.empty() && track.rotations.empty() && track.scales.empty()))
                return reject("Invalid, duplicate or empty animation track binding");
            previous_bone = track.bone;
            if (!valid_keys(track.translations, finite) ||
                !valid_keys(track.rotations, [](const glm::quat& q) {
                    return std::abs(glm::dot(q, q) - 1.f) <= 1e-4f;
                }) ||
                !valid_keys(track.scales, [&](const glm::vec3& scale) {
                    return finite(scale) && std::abs(scale.x * scale.y * scale.z) > 1e-8f &&
                        std::isfinite(scale.x * scale.y * scale.z);
                }))
                return reject("Invalid animation key order, value or key budget");
            for (std::size_t i = 1; i < track.scales.size(); ++i)
                for (int axis = 0; axis < 3; ++axis)
                    if (std::signbit(track.scales[i - 1].value[axis]) != std::signbit(track.scales[i].value[axis]))
                        return reject("Animation scale crosses a singular pose");
        }
        return true;
    }

    bool binds(const SkeletonAsset& rig) const {
        return model == rig.model && prefab == rig.prefab && skeleton == rig.handle &&
            std::ranges::all_of(tracks, [&](const auto& track) {
                return std::ranges::find(rig.bones, track.bone, &SkeletonBone::node) != rig.bones.end();
            });
    }

    double sample_time(double seconds, bool loop) const noexcept {
        if (!std::isfinite(seconds) || seconds <= 0 || duration <= 0) return 0;
        return loop ? std::fmod(seconds, duration) : std::min(seconds, duration);
    }
};

template<class T, class Interpolate>
T sample_animation_keys(const std::vector<AnimationKey<T>>& keys, double seconds, T authored, Interpolate interpolate) {
    if (keys.empty()) return authored;
    const auto next = std::ranges::upper_bound(keys, seconds, {}, &AnimationKey<T>::seconds);
    if (next == keys.begin()) return next->value;
    if (next == keys.end()) return keys.back().value;
    const auto& previous = *(next - 1);
    return interpolate(previous.value, next->value, static_cast<float>((seconds - previous.seconds) /
        (next->seconds - previous.seconds)));
}

} // namespace sentwin::assets
