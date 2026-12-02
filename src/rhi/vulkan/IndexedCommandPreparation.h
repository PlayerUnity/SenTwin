#pragma once
#include <vulkan/vulkan.h>
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

namespace sentwin::rhi::vulkan {
inline bool same_indexed_command(const VkDrawIndexedIndirectCommand& a,
                                 const VkDrawIndexedIndirectCommand& b) {
    return a.indexCount == b.indexCount && a.instanceCount == b.instanceCount &&
        a.firstIndex == b.firstIndex && a.vertexOffset == b.vertexOffset &&
        a.firstInstance == b.firstInstance;
}

// CPU layout only. Groups retain first-encounter order, including mixed draw
// paths whose fallback membership can change independently of the static cache.
class IndexedCommandPreparation {
public:
    struct Range { uint32_t first = 0, count = 0; };
    void begin(size_t groups) {
        cursor_ = 0; changed_ = 0; rebuilt_ = false;
        dirty_ = ranges_.size() != groups;
        ranges_.resize(groups);
    }
    void append(size_t group, const VkDrawIndexedIndirectCommand& command) {
        assert(group < ranges_.size());
        const bool existing = cursor_ < items_.size();
        if (!existing) { items_.push_back({group, command}); dirty_ = true; ++changed_; }
        else {
            auto& old = items_[cursor_];
            if (old.group != group) dirty_ = true;
            if (!same_indexed_command(old.command, command)) {
                old.command = command; ++changed_;
                if (!dirty_) flat_[mapping_[cursor_]] = command;
            }
            old.group = group;
        }
        ++cursor_;
    }
    void finish() {
        if (cursor_ != items_.size()) { items_.resize(cursor_); dirty_ = true; }
        if (!dirty_) return;
        rebuilt_ = true;
        order_.clear();
        std::fill(ranges_.begin(), ranges_.end(), Range{});
        for (const auto& item : items_) {
            auto& range = ranges_[item.group];
            if (!range.count) order_.push_back(item.group);
            ++range.count;
        }
        uint32_t first = 0;
        for (size_t group : order_) {
            ranges_[group].first = first;
            first += ranges_[group].count;
        }
        offsets_.resize(ranges_.size());
        for (size_t i = 0; i < ranges_.size(); ++i) offsets_[i] = ranges_[i].first;
        mapping_.resize(items_.size()); flat_.resize(items_.size());
        for (size_t i = 0; i < items_.size(); ++i) {
            const size_t index = offsets_[items_[i].group]++;
            mapping_[i] = index; flat_[index] = items_[i].command;
        }
    }
    const auto& commands() const { return flat_; }
    const auto& order() const { return order_; }
    Range range(size_t group) const { return ranges_.at(group); }
    bool rebuilt() const { return rebuilt_; }
    size_t changed() const { return changed_; }
private:
    struct Item { size_t group; VkDrawIndexedIndirectCommand command; };
    std::vector<Item> items_;
    std::vector<VkDrawIndexedIndirectCommand> flat_;
    std::vector<size_t> mapping_, order_;
    std::vector<uint32_t> offsets_;
    std::vector<Range> ranges_;
    size_t cursor_ = 0, changed_ = 0;
    bool dirty_ = true, rebuilt_ = false;
};

// Shadow values are CPU-owned, not read back from potentially write-combined
// mapped GPU memory. Validity is per image slot AND absolute command offset.
class MappedIndirectCommandUpdates {
public:
    void reset(size_t slots) { slots_.assign(slots, {}); writable_ = SIZE_MAX; }
    void begin_writable_slot(size_t slot) { assert(slot < slots_.size()); writable_ = slot; }
    void gpu_write(size_t slot, size_t first, size_t count) {
        assert(slot == writable_);
        auto& entries = slots_.at(slot);
        const size_t end = std::min(entries.size(), first + count);
        for (size_t i = first; i < end; ++i) entries[i].valid = false;
    }
    size_t write(size_t slot, size_t first,
                 std::span<const VkDrawIndexedIndirectCommand> commands,
                 VkDrawIndexedIndirectCommand* mapped, bool force = false) {
        assert(slot == writable_);
        auto& entries = slots_.at(slot);
        entries.resize(std::max(entries.size(), first + commands.size()));
        size_t bytes = 0, i = 0;
        const auto needs_write = [&](size_t index) {
            const auto& old = entries[first + index];
            return force || !old.valid || !same_indexed_command(old.value, commands[index]);
        };
        while (i < commands.size()) {
            if (!needs_write(i)) { ++i; continue; }
            const size_t begin = i;
            do { entries[first + i] = {commands[i], true}; ++i; }
            while (i < commands.size() && needs_write(i));
            const size_t copied = (i - begin) * sizeof(VkDrawIndexedIndirectCommand);
            std::memcpy(mapped + first + begin, commands.data() + begin, copied);
            bytes += copied;
        }
        return bytes;
    }
private:
    struct Entry { VkDrawIndexedIndirectCommand value{}; bool valid = false; };
    std::vector<std::vector<Entry>> slots_;
    size_t writable_ = SIZE_MAX;
};
} // namespace sentwin::rhi::vulkan
