#pragma once
#include "GameObjectId.h"
#include <functional>
#include <cstdint>
namespace sentwin::scene {
enum class PointShadowState { Disabled, Inactive, Waiting, NoBudget, AllocationFailed, Invalid, AlphaUnavailable, Capacity, NoCasters, Ready, Unsupported, Unavailable };
struct PointShadowStatus {
    PointShadowState state=PointShadowState::Unavailable;
    uint32_t resolution=0,faces=0,casters=0,draw_calls=0;
    float near_plane=0,far_plane=0;
    bool depth_reused=false,resolution_fallback=false;
};
using PointShadowInspectorQuery=std::function<PointShadowStatus(uint64_t,const GameObjectId&)>;
inline const char* point_shadow_state_text(PointShadowState s) {
    switch(s){
    case PointShadowState::Disabled:return "Shadows disabled";
    case PointShadowState::Inactive:return "Light or ancestor inactive, or intensity is zero";
    case PointShadowState::Waiting:return "Waiting for current shadow frame";
    case PointShadowState::NoBudget:return "No shadow budget; lighting remains enabled";
    case PointShadowState::AllocationFailed:return "Shadow allocation failed; lighting remains enabled";
    case PointShadowState::Invalid:return "Invalid point shadow projection";
    case PointShadowState::AlphaUnavailable:return "Mask alpha texture unavailable; shadow disabled";
    case PointShadowState::Capacity:return "Shadow draw budget exceeded; shadow disabled";
    case PointShadowState::NoCasters:return "No ready shadow casters";
    case PointShadowState::Ready:return "Point shadow active";
    case PointShadowState::Unsupported:return "Point shadows need the 22-sampler profile; lighting remains enabled";
    default:return "Point shadow renderer unavailable";
    }
}
}
