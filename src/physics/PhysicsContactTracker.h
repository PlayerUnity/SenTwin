#pragma once

#include "PhysicsContactEvent.h"

#include <map>
#include <optional>
#include <vector>

namespace sentwin::physics {

// Main-thread-only pair state. A lookup resolves stable body identities after
// Jolt's worker callbacks have finished, never from a contact callback.
class PhysicsContactTracker final {
public:
    using IdentityLookup = std::optional<PhysicsBodyIdentity>(*)(
        void*, PhysicsBodyHandle);
    void process(const PhysicsContactSamples& samples,
        const PhysicsWorldScope& scope, PhysicsGeneration generation,
        void* lookup_context, IdentityLookup lookup);
    void remove_body(PhysicsBodyHandle body);
    std::vector<PhysicsContactEvent> take_events();
    void clear() noexcept;
    std::size_t active_pairs() const noexcept { return active_.size(); }
    std::uint64_t dropped_samples() const noexcept { return dropped_samples_; }

private:
    struct Key {
        PhysicsBodyHandle a, b;
        std::uint32_t subshape_a = 0, subshape_b = 0;
        auto operator<=>(const Key&) const = default;
    };
    static Key key_for(PhysicsContactSample& sample);
    static PhysicsContactEventType type_for(bool trigger, int phase);
    std::map<Key, PhysicsContactEvent> active_;
    std::vector<PhysicsContactEvent> pending_;
    std::uint64_t dropped_samples_ = 0;
    PhysicsWorldScope scope_;
    PhysicsGeneration generation_;
};

} // namespace sentwin::physics
