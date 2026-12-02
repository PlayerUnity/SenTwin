#pragma once

#include <cstdint>

namespace sentwin::physics {

struct PhysicsSettings {
    // Leaves headroom beyond the 1,000 Static + 100 Dynamic acceptance scene.
    std::uint32_t max_bodies = 2048;
    std::uint32_t max_body_pairs = 4096;
    std::uint32_t max_contact_constraints = 4096;
    std::uint32_t temp_allocator_bytes = 4 * 1024 * 1024;
    std::uint32_t worker_threads = 1;
    bool queries_hit_triggers = true;
};

} // namespace sentwin::physics
