#pragma once
#include <cstdint>
#include <functional>
#include "GameObjectId.h"
namespace sentwin::scene {
enum class SpotShadowState { Disabled, Inactive, Waiting, NoBudget, AllocationFailed, Invalid, NoCasters, AlphaUnavailable, Capacity, Ready, Unavailable };
struct SpotShadowStatus {
    SpotShadowState state=SpotShadowState::Unavailable;
    std::uint32_t resolution=0,casters=0,draw_calls=0;
    float near_plane=0,far_plane=0;
    std::uint64_t debug_texture=0;
    bool resolution_fallback=false;
};
using SpotShadowInspectorQuery=std::function<SpotShadowStatus(std::uint64_t,const GameObjectId&,bool)>;
inline const char* spot_shadow_state_text(SpotShadowState state) {
    switch(state){
    case SpotShadowState::Disabled:return "Shadows disabled";
    case SpotShadowState::Inactive:return "Light or ancestor inactive";
    case SpotShadowState::Waiting:return "Waiting for current shadow frame";
    case SpotShadowState::NoBudget:return "No shadow budget; lighting remains enabled";
    case SpotShadowState::AllocationFailed:return "Shadow allocation failed; lighting remains enabled";
    case SpotShadowState::Invalid:return "Invalid spotlight projection";
    case SpotShadowState::NoCasters:return "No ready shadow casters";
    case SpotShadowState::AlphaUnavailable:return "Mask alpha texture unavailable; shadow disabled";
    case SpotShadowState::Capacity:return "Shadow draw budget exceeded; shadow disabled";
    case SpotShadowState::Ready:return "Spot shadow active";
    default:return "Spot shadow renderer unavailable";
    }
}
}
