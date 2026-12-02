#pragma once

#include <cstdint>

namespace sentwin::rhi::vulkan {

// Value-only, command-buffer-local geometry state. A new submission scope
// starts unknown: chunk offsets must not be mistaken for page offsets.
class ModelDrawBindingState {
public:
    void reset() noexcept { vertex_valid_ = index_valid_ = false; }

    bool require_vertex(uintptr_t buffer, uint64_t offset) noexcept {
        const bool changed = !vertex_valid_ || vertex_ != buffer ||
            vertex_offset_ != offset;
        vertex_valid_ = true;
        vertex_ = buffer;
        vertex_offset_ = offset;
        return changed;
    }

    bool require_index(uintptr_t buffer, uint64_t offset, uint32_t type) noexcept {
        const bool changed = !index_valid_ || index_ != buffer ||
            index_offset_ != offset || index_type_ != type;
        index_valid_ = true;
        index_ = buffer;
        index_offset_ = offset;
        index_type_ = type;
        return changed;
    }

private:
    uintptr_t vertex_ = 0, index_ = 0;
    uint64_t vertex_offset_ = 0, index_offset_ = 0;
    uint32_t index_type_ = 0;
    bool vertex_valid_ = false, index_valid_ = false;
};

enum class ModelDrawBindingPhase {
    IndexedCollection, MeshletDraw, DirectDraw, IndexedSubmission, LegacyDraw
};

// The collection path cannot invoke the binding emitter. Actual draws use
// the same gate, making the collection/submission boundary testable without
// a Vulkan device. Instance data is supplied by the enclosing draw pass.
template<class Emit>
bool emit_model_draw_bindings(ModelDrawBindingPhase phase, Emit&& emit) {
    if (phase == ModelDrawBindingPhase::IndexedCollection) return false;
    emit();
    return true;
}

} // namespace sentwin::rhi::vulkan
