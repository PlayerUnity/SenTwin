#pragma once

#include "ChunkPriorityCalculator.h"
#include <cstddef>
#include <cstdint>
#include <vector>

// A value-only extension of the demand working set, not a resource cache.
// Camera changes invalidate geometry, not candidate membership. History,
// selection, loading age and residency are deliberately excluded.
struct ChunkPriorityGeometryKey {
    uint64_t membership = 0;
    uint64_t camera = 0;
    uint64_t transform = 0;
    uint64_t lod_metadata = 0;
    uint64_t viewport = 0;
    bool operator==(const ChunkPriorityGeometryKey&) const = default;
};

class ChunkPriorityGeometryCache {
public:
    bool begin(const ChunkPriorityGeometryKey& key) {
        const bool hit = valid_ && key_ == key;
        if (!hit) {
            key_ = key;
            results_.clear();
            valid_ = false;
        }
        return hit;
    }
    template<class Calculate>
    ChunkPriorityResult resolve(size_t index, Calculate&& calculate) {
        if (index < results_.size()) return results_[index];
        // The caller visits the canonical binding/chunk order.
        results_.push_back(calculate());
        return results_.back();
    }
    void finish(size_t visited) {
        valid_ = visited == results_.size();
        if (!valid_) results_.clear();
    }
    void reset() { valid_ = false; results_.clear(); }
    bool valid() const { return valid_; }
    const ChunkPriorityGeometryKey& key() const { return key_; }

private:
    ChunkPriorityGeometryKey key_;
    std::vector<ChunkPriorityResult> results_;
    bool valid_ = false;
};
