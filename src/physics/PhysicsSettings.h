#pragma once

#include <cstdint>

namespace nexus::physics {

struct PhysicsSettings {
    std::uint32_t max_bodies = 1024;
    std::uint32_t max_body_pairs = 1024;
    std::uint32_t max_contact_constraints = 1024;
    std::uint32_t temp_allocator_bytes = 4 * 1024 * 1024;
    std::uint32_t worker_threads = 1;
};

} // namespace nexus::physics
