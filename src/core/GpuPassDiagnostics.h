#pragma once
#include <array>
#include <cstdint>
#include <cstddef>
#include <cmath>
#include <limits>
#include <atomic>

namespace sentwin::core::diagnostics {
// Inclusive Model timing contains Cull/Occlusion/Compact/Geometry. Never sum
// parents and children. Bottom-of-pipe boundaries include dependency bubbles.
enum class GpuPass : uint32_t {
    Frame, Preview, Shadow, SceneHiZ, GameHiZ, SceneBackground, GameBackground,
    SceneModel, GameModel, SceneCull, GameCull, SceneOcclusion, GameOcclusion,
    SceneCompact, GameCompact, SceneGeometry, GameGeometry, SceneGrid, GameGrid,
    SelectionMask, SelectionComposite, RuntimeUI, Presentation,
    DirectionalShadow, SpotShadow, PointShadow, WorldUI, SceneDisplay, GameDisplay,
    SceneView, GameView, Count
};
inline constexpr size_t gpu_pass_count = static_cast<size_t>(GpuPass::Count);
inline constexpr uint32_t gpu_instance_capacity = 96, gpu_max_slots = 8;
inline constexpr uint32_t gpu_query_stride = gpu_instance_capacity * 2;
inline constexpr std::array<const char*, gpu_pass_count> gpu_pass_names{
    "Frame", "Preview", "Shadow", "SceneHiZ", "GameHiZ", "SceneBackground", "GameBackground",
    "SceneModel", "GameModel", "SceneCull", "GameCull", "SceneOcclusion", "GameOcclusion",
    "SceneCompact", "GameCompact", "SceneGeometry", "GameGeometry", "SceneGrid", "GameGrid",
    "SelectionMask", "SelectionComposite", "RuntimeUI", "Presentation",
    "DirectionalShadow", "SpotShadow", "PointShadow", "WorldUI", "SceneDisplay", "GameDisplay", "SceneView", "GameView"};
constexpr uint32_t gpu_query_index(uint32_t slot, GpuPass pass, bool end) {
    return slot * gpu_query_stride + uint32_t(pass) * 2 + uint32_t(end);
}
constexpr uint64_t gpu_pass_bit(GpuPass pass) { return size_t(pass) < gpu_pass_count ? uint64_t{1} << uint32_t(pass) : 0; }
static_assert(gpu_pass_count < 64);
static_assert(gpu_pass_count <= gpu_instance_capacity);
inline double timestamp_milliseconds(uint64_t begin, uint64_t end, unsigned bits, double period_ns) noexcept {
    if (!bits || bits > 64 || !(period_ns > 0) || !std::isfinite(period_ns)) return -1;
    const uint64_t mask = bits == 64 ? UINT64_MAX : (uint64_t{1} << bits) - 1;
    const auto result = static_cast<double>((end - begin) & mask) * period_ns / 1'000'000.0;
    return std::isfinite(result) ? result : -1;
}
enum class GpuSampleState : uint8_t { Valid, NotExecuted, Disabled, UnsupportedQueue, InvalidPeriod,
    PoolUnavailable, NotReady, NotSubmitted, ReadError, InvalidRecording, CapacityExceeded, UnsafeReuse, WrapAmbiguous };
inline constexpr std::array gpu_state_names{"Valid", "NotExecuted", "Disabled", "UnsupportedQueue", "InvalidPeriod",
    "PoolUnavailable", "NotReady", "NotSubmitted", "ReadError", "InvalidRecording", "CapacityExceeded", "UnsafeReuse", "WrapAmbiguous"};
enum class GpuView : uint8_t { Shared, Scene, Game, Preview, Presentation };
inline constexpr std::array gpu_view_names{"Shared", "Scene", "Game", "Preview", "Presentation"};
struct GpuPassIdentity {
    GpuView view = GpuView::Shared;
    uint64_t owner = 0, generation = 0, view_revision = 0;
    uint32_t face = UINT32_MAX, width = 0, height = 0;
};
struct GpuFrameIdentity {
    uint64_t renderer = 0, host_frame = 0, render_frame = 0, capture = 0;
    uint64_t project = 0, operation = 0, scene_scope = 0, scene_lifetime = 0, scene_revision = 0, swapchain_generation = 0;
    uint64_t submission = 0, submitted_ns = 0, completed_render_frame = 0, completed_host_frame = 0, completed_ns = 0;
    uint32_t frame_slot = 0, queue_family = 0, queue_index = 0;
    unsigned context = 0, flags = 0;
};
struct GpuPassSample {
    GpuPass pass = GpuPass::Frame;
    GpuPassIdentity identity{};
    GpuSampleState state = GpuSampleState::NotReady;
    uint64_t begin_tick = 0, end_tick = 0;
    double milliseconds = -1;
    bool closed = false, executed = true;
};
struct GpuFrameSample {
    GpuFrameIdentity tag{};
    GpuSampleState state = GpuSampleState::Disabled;
    unsigned valid_bits = 0;
    double period_ns = 0;
    uint32_t count = 0, dropped = 0, faults = 0;
    std::array<GpuPassSample, gpu_instance_capacity> passes{};
    GpuSampleState pass_state(GpuPass pass) const noexcept {
        if (state != GpuSampleState::Valid) return state;
        for (uint32_t i=0;i<count;++i) if (passes[i].pass==pass) return passes[i].state;
        return dropped ? GpuSampleState::CapacityExceeded : GpuSampleState::NotExecuted;
    }
};
struct GpuQueryToken { uint64_t recording = 0; uint32_t index = UINT32_MAX; bool valid() const noexcept { return index < gpu_instance_capacity; } };
inline std::atomic<uint64_t> gpu_recording_sequence{1};
enum class GpuSlotPhase { Idle, Recording, Recorded, Submitted };
// Pure state machine shared by production recording and CPU/Vulkan tests.
// Caller must supply the existing fence-complete safe point, never a wait here.
struct GpuFrameLedger {
    GpuFrameSample sample{};
    GpuSlotPhase phase = GpuSlotPhase::Idle;
    uint64_t recording = 0;
    bool begin(GpuFrameIdentity tag, unsigned bits, double period, GpuSampleState capability) noexcept {
        if (phase != GpuSlotPhase::Idle) { ++sample.faults; return false; }
        sample = {}; sample.tag = tag; sample.valid_bits = bits; sample.period_ns = period; sample.state = capability;
        recording = gpu_recording_sequence.fetch_add(1, std::memory_order_relaxed);
        phase = GpuSlotPhase::Recording; return true;
    }
    GpuQueryToken open(GpuPass pass, GpuPassIdentity identity = {}) noexcept {
        if (phase != GpuSlotPhase::Recording || sample.state != GpuSampleState::Valid) return {};
        if (size_t(pass) >= gpu_pass_count) { ++sample.faults; return {}; }
        if (sample.count == gpu_instance_capacity) { ++sample.dropped; return {}; }
        const auto index = sample.count++;
        sample.passes[index] = {pass,identity}; return {recording,index};
    }
    bool close(GpuQueryToken token, bool executed = true) noexcept {
        if (phase != GpuSlotPhase::Recording || token.recording != recording || token.index >= sample.count || sample.passes[token.index].closed) {
            ++sample.faults; return false;
        }
        auto& row = sample.passes[token.index]; row.closed = true; row.executed = executed; return true;
    }
    bool seal() noexcept { if (phase != GpuSlotPhase::Recording) return false; phase=GpuSlotPhase::Recorded; return true; }
    bool submit(uint64_t serial, uint64_t now_ns) noexcept {
        if (phase != GpuSlotPhase::Recorded || !serial) return false;
        sample.tag.submission=serial;sample.tag.submitted_ns=now_ns;phase=GpuSlotPhase::Submitted;return true;
    }
    bool resolve(bool fence_complete, uint64_t completed_render, uint64_t completed_host, uint64_t now_ns,
        const std::array<uint64_t,gpu_instance_capacity*4>& values, GpuSampleState read_state) noexcept {
        if (phase != GpuSlotPhase::Submitted || !fence_complete) return false;
        sample.tag.completed_render_frame=completed_render;sample.tag.completed_host_frame=completed_host;sample.tag.completed_ns=now_ns;
        if (sample.state==GpuSampleState::Valid) {
            for(uint32_t i=0;i<sample.count;++i) {
                auto& row=sample.passes[i];
                if(!row.closed)row.state=GpuSampleState::InvalidRecording;
                else if(!row.executed)row.state=GpuSampleState::NotExecuted;
                else if(read_state!=GpuSampleState::Valid && read_state!=GpuSampleState::NotReady)row.state=read_state;
                else if(!values[i*4+1]||!values[i*4+3])row.state=GpuSampleState::NotReady;
                else {
                    row.begin_tick=values[i*4];row.end_tick=values[i*4+2];
                    row.milliseconds=timestamp_milliseconds(row.begin_tick,row.end_tick,sample.valid_bits,sample.period_ns);
                    row.state=row.milliseconds>=0?GpuSampleState::Valid:GpuSampleState::InvalidPeriod;
                    if(sample.valid_bits<64 && sample.valid_bits && now_ns>=sample.tag.submitted_ns &&
                        double(now_ns-sample.tag.submitted_ns)>=std::ldexp(sample.period_ns,int(sample.valid_bits))) {
                        row.state=GpuSampleState::WrapAmbiguous;row.milliseconds=-1;
                    }
                }
            }
            if(sample.count && sample.passes[0].pass==GpuPass::Frame)sample.state=sample.passes[0].state;
            else if(!sample.count)sample.state=GpuSampleState::NotExecuted;
        }
        phase=GpuSlotPhase::Idle;return true;
    }
    bool cancel() noexcept {
        if(phase!=GpuSlotPhase::Recording && phase!=GpuSlotPhase::Recorded)return false;
        sample.state=GpuSampleState::NotSubmitted;
        for(uint32_t i=0;i<sample.count;++i){sample.passes[i].state=GpuSampleState::NotSubmitted;sample.passes[i].milliseconds=-1;}
        phase=GpuSlotPhase::Idle;return true;
    }
};
}
