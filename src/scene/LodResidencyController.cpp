#include "LodResidencyController.h"

#include <algorithm>
#include <cmath>

std::string make_lod_consumer_key(
    bool scene_view, std::string_view game_object_id,
    std::string_view mesh_uuid, uint32_t chunk_index) {
    std::string key = scene_view ? "Scene:" : "Game:";
    key.append(game_object_id);
    key.push_back(':');
    key.append(mesh_uuid);
    key.push_back(':');
    key.append(std::to_string(chunk_index));
    return key;
}

LodResidencyController::LodResidencyController(
    LodSelectionPolicy policy)
    : policy_(policy) {}

bool LodResidencyController::available(
    const std::vector<bool>& values,
    uint32_t lod) const {
    return lod < values.size() && values[lod];
}

float LodResidencyController::projected_error(
    const LodSelectionInput& input,
    uint32_t lod) const {
    if (lod >= input.geometric_errors.size())
        return 0.0f;
    return input.geometric_errors[lod] *
        std::max(input.world_scale, 0.0f) *
        std::max(input.viewport_height, 1.0f) /
        std::max(input.distance, 0.001f);
}

uint32_t LodResidencyController::desired_lod(
    const LodSelectionInput& input) const {
    if (input.geometric_errors.empty()) return 0;
    if (input.projected_radius_pixels >=
        policy_.exact_lod0_radius_pixels)
        return 0;
    if (input.camera_speed >= policy_.fast_motion_threshold)
        return static_cast<uint32_t>(
            input.geometric_errors.size() - 1);
    uint32_t target = 0;
    for (uint32_t lod = 1;
         lod < input.geometric_errors.size();
         ++lod) {
        if (projected_error(input, lod) <=
            policy_.error_pixels)
            target = lod;
    }
    return target;
}

LodSelectionResult LodResidencyController::select(
    const LodSelectionInput& input) {
    LodSelectionResult result;
    if (input.consumer_key.empty() ||
        input.geometric_errors.empty())
        return result;
    const size_t lod_count = input.geometric_errors.size();
    if (statistics_.size() < lod_count)
        statistics_.resize(lod_count);
    for (uint32_t lod = 0; lod < lod_count; ++lod) {
        if (available(input.resident, lod))
            ++statistics_[lod].resident;
    }

    State& state = states_[input.consumer_key];
    const uint32_t target = desired_lod(input);
    result.target_lod = target;
    result.target_requested = true;
    ++statistics_[target].requested;

    if (!state.initialized ||
        state.current_lod >= lod_count ||
        !available(input.resident, state.current_lod)) {
        bool found = available(input.resident, target);
        if (found) {
            state.current_lod = target;
        } else {
            for (uint32_t lod = 0; lod < lod_count; ++lod) {
                if (!available(input.resident, lod)) continue;
                state.current_lod = lod;
                found = true;
                break;
            }
        }
        if (!found) {
            result.current_lod = target;
            result.draw_lod = target;
            result.waiting_for_residency = true;
            result.target_failed =
                available(input.failed, target);
            return result;
        }
        state.last_switch_frame = input.frame;
        state.initialized = true;
        ++generation_;
    }

    result.current_lod = state.current_lod;
    result.draw_lod = state.current_lod;
    result.drawable = true;
    result.target_failed = available(input.failed, target);
    result.waiting_for_residency =
        !available(input.resident, target);

    bool hysteresis_allows = target == state.current_lod;
    if (target < state.current_lod) {
        hysteresis_allows =
            input.projected_radius_pixels >=
                policy_.exact_lod0_radius_pixels ||
            projected_error(input, state.current_lod) >=
            policy_.refine_hysteresis_pixels;
    } else if (target > state.current_lod) {
        hysteresis_allows =
            projected_error(input, target) <=
                policy_.coarsen_hysteresis_pixels ||
            input.camera_speed >= policy_.fast_motion_threshold;
    }
    const bool hold_complete =
        input.frame >= state.last_switch_frame &&
        input.frame - state.last_switch_frame >=
            policy_.minimum_hold_frames;
    if (target != state.current_lod &&
        !result.target_failed &&
        !result.waiting_for_residency &&
        hysteresis_allows &&
        hold_complete) {
        state.current_lod = target;
        state.last_switch_frame = input.frame;
        result.current_lod = target;
        result.draw_lod = target;
        result.switched = true;
        ++generation_;
    }
    ++statistics_[result.draw_lod].draw_count;
    return result;
}

void LodResidencyController::clear_statistics() {
    statistics_.clear();
}

void LodResidencyController::retain_game_objects(
    const std::unordered_set<std::string>& game_object_ids) {
    const size_t previous_size = states_.size();
    std::erase_if(states_, [&game_object_ids](const auto& entry) {
        const std::string& key = entry.first;
        const size_t first = key.find(':');
        if (first == std::string::npos) return true;
        const size_t second = key.find(':', first + 1);
        if (second == std::string::npos) return true;
        return !game_object_ids.contains(
            key.substr(first + 1, second - first - 1));
    });
    if (states_.size() != previous_size) ++generation_;
}

void LodResidencyController::reset() {
    states_.clear();
    clear_statistics();
    ++generation_;
}
