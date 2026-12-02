#pragma once

#include "LocalLightRenderData.h"
#include <optional>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace sentwin::scene {

inline constexpr std::size_t local_light_source_limit = 1024;
inline constexpr std::size_t local_light_candidate_limit = 256;
inline constexpr std::size_t local_light_upload_limit = 32;

// Explicit std140 ABI, shared by mesh.frag binding 3. Both kinds share 32 slots.
// cone_type.z explicitly flags the equal-angle hard edge.
struct alignas(16) LocalLightRecord {
    glm::vec4 position_range{0.0f};
    glm::vec4 color_intensity{0.0f};
    glm::vec4 direction_cos_outer{0.0f};
    glm::vec4 cone_type{0.0f};
};
struct alignas(16) LocalLightUniform {
    glm::uvec4 header{0u};
    std::array<LocalLightRecord, local_light_upload_limit> lights{};
};
static_assert(sizeof(LocalLightRecord) == 64 && alignof(LocalLightRecord) == 16);
static_assert(offsetof(LocalLightRecord, color_intensity) == 16);
static_assert(offsetof(LocalLightRecord, direction_cos_outer) == 32);
static_assert(offsetof(LocalLightRecord, cone_type) == 48);
static_assert(offsetof(LocalLightUniform, lights) == 16);
static_assert(sizeof(LocalLightUniform) == 2064 && alignof(LocalLightUniform) == 16);

struct LocalLightView {
    glm::mat4 view_projection{1.0f}; // Vulkan ZO, same non-jittered view as mesh
    glm::vec3 camera_position{};
    std::uint32_t width = 0, height = 0;
    bool valid = false;
    bool operator==(const LocalLightView&) const = default;
};
struct LocalLightStatistics {
    std::size_t source = 0, inactive = 0, invalid = 0, source_dropped = 0;
    std::size_t frustum_culled = 0, candidate_dropped = 0, upload_dropped = 0;
    std::uint32_t uploaded = 0;
    bool view_valid = false;
    std::uint64_t rebuilds = 0, cache_hits = 0;
    std::array<GameObjectId, local_light_upload_limit> selected_ids{};
    std::array<LocalLightKind, local_light_upload_limit> selected_kinds{};
};

// No Scene, GPU, editor or managed dependency. Borrowed input is never retained.
class LocalLightViewBuilder {
public:
    const LocalLightUniform& build(std::span<const LocalLightRenderData> lights,
        std::uint64_t scope, std::uint64_t generation, const LocalLightView& view);
    const LocalLightStatistics& statistics() const { return statistics_; }
private:
    bool initialized_ = false;
    std::uint64_t scope_ = 0, generation_ = 0;
    LocalLightView view_;
    LocalLightUniform uniform_{};
    LocalLightStatistics statistics_;
};

bool valid_local_light_transform(const glm::mat4& matrix) noexcept;
float point_light_attenuation(float distance, float range) noexcept;
// Published world -Z axis, normalized in double precision. Parent transforms
// apply once; Range/cone stay circular under nonuniform scale.
std::optional<glm::vec3> local_light_direction(const glm::mat4& world) noexcept;
float spot_light_angular_attenuation(float cosine, float inner_full_degrees, float outer_full_degrees) noexcept;

} // namespace sentwin::scene
