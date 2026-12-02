#include "PhysicsContactTracker.h"

#include <algorithm>
#include <tuple>

namespace sentwin::physics {

PhysicsContactTracker::Key PhysicsContactTracker::key_for(PhysicsContactSample& sample) {
    Key key{sample.body_a, sample.body_b, sample.subshape_a, sample.subshape_b};
    if (key.b < key.a) {
        std::swap(key.a, key.b);
        std::swap(key.subshape_a, key.subshape_b);
        for (float& value : sample.normal) value = -value;
        for (float& value : sample.relative_velocity) value = -value;
    }
    return key;
}

PhysicsContactEventType PhysicsContactTracker::type_for(bool trigger, int phase) {
    if (trigger) return phase == 0 ? PhysicsContactEventType::TriggerEnter
        : phase == 1 ? PhysicsContactEventType::TriggerStay
                     : PhysicsContactEventType::TriggerExit;
    return phase == 0 ? PhysicsContactEventType::CollisionEnter
        : phase == 1 ? PhysicsContactEventType::CollisionStay
                     : PhysicsContactEventType::CollisionExit;
}

void PhysicsContactTracker::process(const PhysicsContactSamples& samples,
    const PhysicsWorldScope& scope, PhysicsGeneration generation,
    void* lookup_context, IdentityLookup lookup) {
    if (!scope.valid() || !generation.valid() || !lookup) return;
    if (generation_.valid() && (generation_ != generation || scope_ != scope))
        return;
    if (!generation_.valid()) { scope_ = scope; generation_ = generation; }
    dropped_samples_ += samples.dropped;
    if (samples.dropped) {
        // The buffer overflowed: old pairs cannot safely remain active.
        for (auto& [_, event] : active_) {
            event.type = type_for(event.is_trigger, 2);
            pending_.push_back(event);
        }
        active_.clear();
        return;
    }
    std::map<Key, PhysicsContactSample> final_samples;
    for (PhysicsContactSample sample : samples.values) {
        if (!sample.body_a.valid() || !sample.body_b.valid()) continue;
        const Key key = key_for(sample);
        final_samples[key] = sample; // last callback wins; CCD may emit twice
    }
    for (auto& [key, sample] : final_samples) {
        auto old = active_.find(key);
        if (sample.kind == PhysicsContactSampleKind::Removed) {
            if (old == active_.end()) continue;
            old->second.type = type_for(old->second.is_trigger, 2);
            pending_.push_back(old->second);
            active_.erase(old);
            continue;
        }
        const auto a = lookup(lookup_context, key.a);
        const auto b = lookup(lookup_context, key.b);
        if (!a || !b) continue;
        PhysicsContactEvent event;
        event.scope = scope;
        event.physics_generation = generation;
        event.body_a = key.a; event.body_b = key.b;
        event.game_object_a = a->game_object_id;
        event.game_object_b = b->game_object_id;
        event.collider_a = a->collider_id;
        event.collider_b = b->collider_id;
        event.subshape_a = key.subshape_a;
        event.subshape_b = key.subshape_b;
        std::copy_n(sample.contact_point, 3, event.contact_point);
        std::copy_n(sample.normal, 3, event.normal);
        std::copy_n(sample.relative_velocity, 3, event.relative_velocity);
        event.is_trigger = sample.is_trigger;
        event.type = type_for(sample.is_trigger, old == active_.end() ? 0 : 1);
        pending_.push_back(event);
        event.type = type_for(sample.is_trigger, 1);
        active_[key] = event;
    }
    for (const auto& [key, event] : active_) {
        if (!final_samples.contains(key)) pending_.push_back(event);
    }
}

void PhysicsContactTracker::remove_body(PhysicsBodyHandle body) {
    for (auto it = active_.begin(); it != active_.end();) {
        if (it->first.a != body && it->first.b != body) { ++it; continue; }
        it->second.type = type_for(it->second.is_trigger, 2);
        pending_.push_back(it->second);
        it = active_.erase(it);
    }
}

std::vector<PhysicsContactEvent> PhysicsContactTracker::take_events() {
    auto result = std::move(pending_);
    pending_.clear();
    std::stable_sort(result.begin(), result.end(), [](const auto& a, const auto& b) {
        return std::tie(a.body_a.world_id, a.body_a.index, a.body_a.generation,
            a.subshape_a, a.body_b.index, a.body_b.generation, a.subshape_b, a.type) <
            std::tie(b.body_a.world_id, b.body_a.index, b.body_a.generation,
            b.subshape_a, b.body_b.index, b.body_b.generation, b.subshape_b, b.type);
    });
    return result;
}

void PhysicsContactTracker::clear() noexcept {
    active_.clear();
    pending_.clear();
    dropped_samples_ = 0;
    scope_ = {};
    generation_ = {};
}

} // namespace sentwin::physics
