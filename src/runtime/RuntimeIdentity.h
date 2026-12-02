#pragma once

#include <compare>
#include <cstdint>
#include <string>

// Shared value identities. Player and Editor use exactly the same types/ABI.
namespace sentwin::runtime {

struct SceneIdentity {
    std::string value;

    bool valid() const noexcept { return !value.empty(); }
    auto operator<=>(const SceneIdentity&) const = default;
};

template <typename Tag>
class PlayGeneration {
public:
    constexpr PlayGeneration() noexcept = default;
    explicit constexpr PlayGeneration(std::uint64_t value) noexcept
        : value_(value) {}

    constexpr bool valid() const noexcept { return value_ != 0; }
    constexpr std::uint64_t value() const noexcept { return value_; }
    auto operator<=>(const PlayGeneration&) const = default;

private:
    std::uint64_t value_ = 0;
};

struct AuthoringScopeGenerationTag;
struct PlaySessionGenerationTag;
struct RuntimeEpochTag;
struct RenderGenerationTag;

using AuthoringScopeGeneration =
    PlayGeneration<AuthoringScopeGenerationTag>;
using PlaySessionGeneration =
    PlayGeneration<PlaySessionGenerationTag>;
using RuntimeEpoch = PlayGeneration<RuntimeEpochTag>;
using RenderGeneration = PlayGeneration<RenderGenerationTag>;

struct AuthoringSceneIdentity {
    SceneIdentity scene_identity;
    AuthoringScopeGeneration scope_generation;

    bool valid() const noexcept {
        return scene_identity.valid() && scope_generation.valid();
    }
    bool operator==(const AuthoringSceneIdentity&) const = default;
};

struct RuntimeSceneIdentity {
    SceneIdentity scene_identity;
    RuntimeEpoch runtime_epoch;
    PlaySessionGeneration play_session_generation;

    bool valid_for_play() const noexcept {
        return scene_identity.valid() && runtime_epoch.valid() &&
            play_session_generation.valid();
    }
    bool operator==(const RuntimeSceneIdentity&) const = default;
};

struct SceneRenderIdentity {
    SceneIdentity scene_identity;
    RuntimeEpoch runtime_epoch;
    RenderGeneration render_generation;

    bool valid() const noexcept {
        return scene_identity.valid() && runtime_epoch.valid() &&
            render_generation.valid();
    }
    bool operator==(const SceneRenderIdentity&) const = default;
};

} // namespace sentwin::runtime

