#pragma once

#include <cstdint>

namespace sentwin::editor {

class SceneLoadRequestState {
public:
    uint64_t begin_request() noexcept {
        ++generation_;
        if (generation_ == 0) ++generation_;
        return generation_;
    }
    void invalidate() noexcept { (void)begin_request(); }
    bool is_current(uint64_t generation) const noexcept {
        return generation != 0 && generation == generation_;
    }
    uint64_t generation() const noexcept { return generation_; }
private:
    uint64_t generation_ = 0;
};

} // namespace sentwin::editor
