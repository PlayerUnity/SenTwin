#include "physics/PhysicsContactTracker.h"
#include "physics/PhysicsRuntimeSession.h"

#include <cstdlib>
#include <iostream>
#include <map>

using namespace sentwin::physics;

namespace {
void require(bool condition, const char* message) {
    if (!condition) { std::cerr << message << '\n'; std::exit(1); }
}

PhysicsWorldScope scope() {
    return {"project-A", {"scene-A"},
        sentwin::runtime::PlaySessionGeneration(1), sentwin::runtime::RuntimeEpoch(1)};
}

struct Identities {
    std::map<PhysicsBodyHandle, PhysicsBodyIdentity> values;
    static std::optional<PhysicsBodyIdentity> lookup(void* context, PhysicsBodyHandle handle) {
        const auto& values = static_cast<Identities*>(context)->values;
        auto it = values.find(handle);
        return it == values.end() ? std::nullopt : std::optional(it->second);
    }
};

PhysicsContactSample sample(PhysicsBodyHandle a, PhysicsBodyHandle b,
    PhysicsContactSampleKind kind = PhysicsContactSampleKind::Touch,
    bool trigger = false) {
    PhysicsContactSample result;
    result.body_a = a; result.body_b = b;
    result.kind = kind; result.is_trigger = trigger;
    result.normal[0] = 1.0f;
    result.relative_velocity[0] = 2.0f;
    return result;
}

void tracker_transitions() {
    PhysicsContactTracker tracker;
    const PhysicsBodyHandle a{0, 1, 9}, b{1, 1, 9};
    Identities identities{{{a, {GameObjectId("A"), {10}}},
                            {b, {GameObjectId("B"), {11}}}}};
    const auto generation = PhysicsGeneration{7};
    PhysicsContactSamples duplicates;
    duplicates.values = {sample(b, a), sample(a, b), sample(a, b)};
    tracker.process(duplicates, scope(), generation, &identities, &Identities::lookup);
    auto events = tracker.take_events();
    require(events.size() == 1 && events[0].type == PhysicsContactEventType::CollisionEnter &&
        events[0].game_object_a == GameObjectId("A") &&
        events[0].game_object_b == GameObjectId("B") &&
        tracker.active_pairs() == 1, "Duplicate contacts did not merge to one Enter");
    tracker.process({}, scope(), generation, &identities, &Identities::lookup);
    events = tracker.take_events();
    require(events.size() == 1 && events[0].type == PhysicsContactEventType::CollisionStay,
        "Active pair did not produce deterministic Stay");
    tracker.process({{sample(a, b, PhysicsContactSampleKind::Removed)}},
        scope(), generation, &identities, &Identities::lookup);
    events = tracker.take_events();
    require(events.size() == 1 && events[0].type == PhysicsContactEventType::CollisionExit &&
        tracker.active_pairs() == 0, "Removed contact did not produce one Exit");
    tracker.process({{sample(a, b, PhysicsContactSampleKind::Removed)}},
        scope(), generation, &identities, &Identities::lookup);
    require(tracker.take_events().empty(), "Repeated removal produced a duplicate Exit");

    tracker.process({{sample(a, b, PhysicsContactSampleKind::Touch, true)}},
        scope(), generation, &identities, &Identities::lookup);
    events = tracker.take_events();
    require(events.size() == 1 && events[0].type == PhysicsContactEventType::TriggerEnter,
        "Trigger entered collision pipeline");
    tracker.remove_body(b);
    events = tracker.take_events();
    require(events.size() == 1 && events[0].type == PhysicsContactEventType::TriggerExit &&
        tracker.active_pairs() == 0, "Disabled body left an active trigger pair");
    tracker.clear();
    require(tracker.take_events().empty() && tracker.active_pairs() == 0,
        "Stop did not clear contacts");
}

void scope_and_overflow() {
    PhysicsContactTracker tracker;
    const PhysicsBodyHandle a{0, 1, 9}, b{1, 1, 9};
    Identities identities{{{a, {GameObjectId("A"), {10}}},
                            {b, {GameObjectId("B"), {11}}}}};
    tracker.process({{sample(a, b)}}, scope(), {1}, &identities, &Identities::lookup);
    (void)tracker.take_events();
    auto other = scope(); other.project_uuid = "project-B";
    tracker.process({{sample(a, b, PhysicsContactSampleKind::Removed)}},
        other, {1}, &identities, &Identities::lookup);
    tracker.process({{sample(a, b, PhysicsContactSampleKind::Removed)}},
        scope(), {2}, &identities, &Identities::lookup);
    require(tracker.active_pairs() == 1 && tracker.take_events().empty(),
        "Expired Project/PhysicsGeneration changed active contacts");
    PhysicsContactSamples overflow; overflow.dropped = 1;
    tracker.process(overflow, scope(), {1}, &identities, &Identities::lookup);
    auto events = tracker.take_events();
    require(events.size() == 1 && events[0].type == PhysicsContactEventType::CollisionExit &&
        tracker.active_pairs() == 0 && tracker.dropped_samples() == 1,
        "Contact buffer overflow left an unbounded stale pair");
}

void jolt_contacts() {
    PhysicsRuntimeSession session(scope());
    require(session.initialize().success(), "Physics session initialization failed");
    PhysicsBodyDescriptor floor;
    floor.box_half_extent[0] = floor.box_half_extent[2] = 5.0f;
    floor.box_half_extent[1] = 0.5f;
    const auto ground = session.world().create_body({GameObjectId("ground"), {1}}, floor);
    PhysicsBodyDescriptor ball;
    ball.motion = PhysicsMotionType::Dynamic;
    ball.shape = PhysicsShapeType::Sphere;
    ball.pose.position[1] = 0.7f;
    const auto moving = session.world().create_body({GameObjectId("ball"), {2}}, ball);
    require(ground.result.success() && moving.result.success(), "Contact bodies failed");
    bool entered = false, stayed = false;
    for (int i = 0; i < 120; ++i) {
        require(session.fixed_step(scope(), session.generation(), 1.0f / 60.0f).success(),
            "Jolt contact step failed");
        for (const auto& event : session.take_contact_events(scope(), session.generation())) {
            entered |= event.type == PhysicsContactEventType::CollisionEnter;
            stayed |= event.type == PhysicsContactEventType::CollisionStay;
            require(event.physics_generation == session.generation() &&
                event.scope == scope(), "Contact event lost its Play identity");
        }
        if (entered && stayed) break;
    }
    require(entered && stayed, "Jolt did not deliver Enter and Stay");
    require(session.take_contact_events(scope(), {session.generation().value + 1}).empty(),
        "Expired generation drained current events");
    require(session.world().destroy_body(moving.handle).success(),
        "Destroying the contacting body failed");
    auto events = session.take_contact_events(scope(), session.generation());
    require(events.size() == 1 && events[0].type == PhysicsContactEventType::CollisionExit,
        "Destroy did not retire active contact pair");
    require(session.shutdown().success() &&
        session.take_contact_events(scope(), session.generation()).empty(),
        "Stop leaked contact events");
}

void jolt_triggers_and_workers() {
    PhysicsRuntimeSession session(scope());
    PhysicsSettings settings;
    settings.worker_threads = 4;
    require(session.initialize(settings).success(), "Multi-worker Jolt init failed");
    PhysicsBodyDescriptor sensor;
    sensor.box_half_extent[0] = sensor.box_half_extent[2] = 20.0f;
    sensor.box_half_extent[1] = 0.2f;
    sensor.is_trigger = true;
    const auto trigger = session.world().create_body({GameObjectId("trigger"), {1}}, sensor);
    require(trigger.result.success(), "Trigger body failed");
    for (int i = 0; i < 16; ++i) {
        PhysicsBodyDescriptor ball;
        ball.motion = PhysicsMotionType::Dynamic;
        ball.shape = PhysicsShapeType::Sphere;
        ball.pose.position[0] = (static_cast<float>(i) - 7.5f) * 2.1f;
        ball.pose.position[1] = 1.5f;
        const auto created = session.world().create_body(
            {GameObjectId("ball-" + std::to_string(i)), {static_cast<std::uint64_t>(i + 2)}},
            ball);
        require(created.result.success(), "Concurrent contact ball failed");
    }
    int trigger_enters = 0, trigger_exits = 0;
    for (int frame = 0; frame < 120; ++frame) {
        require(session.fixed_step(scope(), session.generation(), 1.0f / 60.0f).success(),
            "Concurrent Jolt step failed");
        for (const auto& event : session.take_contact_events(scope(), session.generation())) {
            require(event.is_trigger && event.type != PhysicsContactEventType::CollisionEnter,
                "Sensor produced a collision response event");
            trigger_enters += event.type == PhysicsContactEventType::TriggerEnter;
            trigger_exits += event.type == PhysicsContactEventType::TriggerExit;
        }
    }
    require(trigger_enters == 16 && trigger_exits == 16 &&
        session.world().active_contact_pairs() == 0 &&
        session.world().dropped_contact_samples() == 0,
        "Multi-worker trigger contacts were lost or not retired");
    PhysicsPose pose;
    auto handle = session.world().find_body({2});
    require(handle && session.world().get_body_pose(*handle, pose).success() &&
        pose.position[1] < -1.0f,
        "Trigger incorrectly applied solid collision response");
    require(session.shutdown().success(), "Multi-worker trigger Stop failed");
}
} // namespace

int main() {
    tracker_transitions();
    scope_and_overflow();
    jolt_contacts();
    jolt_triggers_and_workers();
}
