#include "LocalLightViewBuilder.h"
#include "Frustum.h"
#include <algorithm>
#include <cmath>

namespace sentwin::scene {
namespace {
bool finite(const glm::mat4& matrix) {
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r)
            if (!std::isfinite(matrix[c][r])) return false;
    return true;
}
struct Candidate {
    const LocalLightRenderData* source = nullptr;
    int rank = 0;
};
}

bool valid_local_light_transform(const glm::mat4& m) noexcept {
    // Generic inverse/multiply in the published render-pose path can round the
    // affine bottom row. Do not reject valid parent poses for that roundoff.
    constexpr float affine_tolerance = 1.e-5f;
    if (!finite(m) || std::abs(m[0][3]) > affine_tolerance || std::abs(m[1][3]) > affine_tolerance ||
        std::abs(m[2][3]) > affine_tolerance || std::abs(m[3][3] - 1.f) > affine_tolerance)
        return false;
    const glm::dvec3 a(m[0]), b(m[1]), c(m[2]);
    const double scale = glm::length(a) * glm::length(b) * glm::length(c);
    return scale > 0 && std::isfinite(scale) &&
        std::abs(glm::dot(a, glm::cross(b, c))) / scale > 1.e-6;
}

float point_light_attenuation(float d, float range) noexcept {
    if (!std::isfinite(d) || !std::isfinite(range) || range <= 0 || d <= 1.e-6f || d >= range)
        return 0;
    const float x = d / range;
    const float window = std::max(1.f - x*x*x*x, 0.f);
    return window * window / (1.f + d*d);
}

std::optional<glm::vec3> local_light_direction(const glm::mat4& world) noexcept {
    if (!valid_local_light_transform(world)) return std::nullopt;
    const glm::dvec3 axis = -glm::dvec3(world[2]);
    const double length = glm::length(axis);
    if (!std::isfinite(length) || length <= 0) return std::nullopt;
    return glm::vec3(axis / length);
}

float spot_light_angular_attenuation(float cosine, float inner, float outer) noexcept {
    if (!std::isfinite(cosine) || !valid_local_light(SpotLightData{{1,1,1},1,1,inner,outer})) return 0;
    const float ci = std::cos(glm::radians(inner * .5f));
    const float co = std::cos(glm::radians(outer * .5f));
    // Nearly identical full angles can round to equal float cosines too.
    if (inner == outer || ci <= co) return cosine >= co ? 1.f : 0.f;
    const float t = std::clamp((cosine - co) / (ci - co), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}

const LocalLightUniform& LocalLightViewBuilder::build(
    std::span<const LocalLightRenderData> lights, std::uint64_t scope,
    std::uint64_t generation, const LocalLightView& view) {
    if (initialized_ && scope_ == scope && generation_ == generation && view_ == view) {
        ++statistics_.cache_hits;
        return uniform_;
    }
    initialized_ = true;
    scope_ = scope;
    generation_ = generation;
    view_ = view;
    const auto rebuilds = statistics_.rebuilds + 1;
    const auto hits = statistics_.cache_hits;
    statistics_ = {};
    statistics_.rebuilds = rebuilds;
    statistics_.cache_hits = hits;
    statistics_.source = lights.size();
    uniform_ = {};
    statistics_.view_valid = scope != 0 && view.valid && view.width && view.height &&
        finite(view.view_projection) && std::isfinite(view.camera_position.x) &&
        std::isfinite(view.camera_position.y) && std::isfinite(view.camera_position.z) &&
        std::isfinite(glm::determinant(view.view_projection)) &&
        glm::determinant(view.view_projection) != 0;
    if (!statistics_.view_valid) return uniform_;

    // Source order cannot affect selection. Only build the bounded max heap
    // when an actual overflow requires stable-key truncation; the common
    // <=1024-source case does not need heap maintenance at all.
    std::array<const LocalLightRenderData*, local_light_source_limit> sources{};
    std::size_t count = 0;
    bool source_heap = false;
    const auto id_less = [](auto* a, auto* b) { return local_light_key_less(*a, *b); };
    for (const auto& light : lights) {
        if (!light.active || light.light.intensity == 0) {
            ++statistics_.inactive;
            continue;
        }
        if (!light.game_object_id.valid() || !valid_local_light(light) ||
            !valid_local_light_transform(light.world_transform)) {
            ++statistics_.invalid;
            continue;
        }
        if (count < sources.size()) {
            sources[count++] = &light;
        } else {
            ++statistics_.source_dropped;
            if (!source_heap) {
                std::make_heap(sources.begin(), sources.end(), id_less);
                source_heap = true;
            }
            if (id_less(&light, sources[0])) {
                std::pop_heap(sources.begin(), sources.end(), id_less);
                sources.back() = &light;
                std::push_heap(sources.begin(), sources.end(), id_less);
            }
        }
    }
    const Frustum frustum = Frustum::from_view_projection(view.view_projection);
    std::array<Candidate, local_light_source_limit> candidates{};
    std::size_t candidate_count = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const auto& light = *sources[i];
        const glm::vec3 position(light.world_transform[3]);
        const float range = light.light.range;
        // Sphere-enclosing AABB is deliberately conservative; off-screen centers
        // can illuminate visible surfaces. Never use mesh/Hi-Z occlusion here.
        if (!frustum.intersects(Aabb(position - glm::vec3(range), position + glm::vec3(range)))) {
            ++statistics_.frustum_culled;
            continue;
        }
        const glm::dvec3 delta = glm::dvec3(position) - glm::dvec3(view.camera_position);
        const double r2 = double(range) * range;
        const auto color = light.light.color;
        const double luminance = .2126*color.r + .7152*color.g + .0722*color.b;
        const double score = light.light.intensity * luminance * r2 / (r2 + glm::dot(delta, delta));
        candidates[candidate_count++] = {&light, int(std::floor(16 * std::log2(1 + score)))};
    }
    std::sort(candidates.begin(), candidates.begin() + candidate_count,
        [](const Candidate& a, const Candidate& b) {
            return a.rank != b.rank ? a.rank > b.rank :
                local_light_key_less(*a.source, *b.source);
        });
    statistics_.candidate_dropped = candidate_count > local_light_candidate_limit
        ? candidate_count - local_light_candidate_limit : 0;
    candidate_count = std::min(candidate_count, local_light_candidate_limit);
    statistics_.upload_dropped = candidate_count > local_light_upload_limit
        ? candidate_count - local_light_upload_limit : 0;
    candidate_count = std::min(candidate_count, local_light_upload_limit);
    std::sort(candidates.begin(), candidates.begin() + candidate_count,
        [](const Candidate& a, const Candidate& b) { return local_light_key_less(*a.source, *b.source); });
    for (std::size_t i = 0; i < candidate_count; ++i) {
        const auto& light = *candidates[i].source;
        uniform_.lights[i].position_range = glm::vec4(glm::vec3(light.world_transform[3]), light.light.range);
        uniform_.lights[i].color_intensity = glm::vec4(light.light.color, light.light.intensity);
        if (light.kind == LocalLightKind::Spot) {
            const float ci = std::cos(glm::radians(light.spot_angles.x * .5f));
            const float co = std::cos(glm::radians(light.spot_angles.y * .5f));
            uniform_.lights[i].direction_cos_outer = glm::vec4(*local_light_direction(light.world_transform), co);
            uniform_.lights[i].cone_type = {ci, 1.f, light.spot_angles.x == light.spot_angles.y || ci <= co ? 1.f : 0.f, 0.f};
        }
        statistics_.selected_ids[i] = light.game_object_id;
        statistics_.selected_kinds[i] = light.kind;
    }
    uniform_.header.x = statistics_.uploaded = static_cast<std::uint32_t>(candidate_count);
    return uniform_;
}
} // namespace sentwin::scene
