#include "../../src/scene/ModelRuntimeResourceReferences.h"

#include <iostream>

namespace {

bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}

std::vector<ModelRuntimeResourceKey> resources() {
    return {
        {ModelRuntimeResourceType::Mesh, "mesh-a"},
        {ModelRuntimeResourceType::Texture, "texture-a"},
        {ModelRuntimeResourceType::Chunk, "mesh-a", 0},
    };
}

} // namespace

int main() {
    bool passed = true;
    ModelRuntimeResourceReferenceTracker tracker;
    const ModelRuntimeResourceKey mesh{
        ModelRuntimeResourceType::Mesh, "mesh-a"};

    tracker.set_owner_references(
        ModelRuntimeReferenceClass::Instance, "instance-a", resources());
    passed &= require(
        tracker.find(mesh).instance_references == 1,
        "Single Model Instance reference was not recorded");

    tracker.set_owner_references(
        ModelRuntimeReferenceClass::Instance, "instance-b", resources());
    passed &= require(
        tracker.find(mesh).instance_references == 2,
        "Two shared Model Instances did not share one resource record");

    tracker.set_owner_references(
        ModelRuntimeReferenceClass::Instance, "instance-copy", resources());
    passed &= require(
        tracker.find(mesh).instance_references == 3,
        "Copied Model Instance did not increment resource references");

    tracker.remove_owner(
        ModelRuntimeReferenceClass::Instance, "instance-a");
    passed &= require(
        tracker.find(mesh).instance_references == 2 &&
        tracker.find(mesh).state ==
            ModelRuntimeResourceState::Referenced,
        "Deleting one shared instance affected remaining instances");

    tracker.set_owner_references(
        ModelRuntimeReferenceClass::CacheWarm, "cache-a", resources());
    tracker.remove_owner(
        ModelRuntimeReferenceClass::Instance, "instance-b");
    tracker.remove_owner(
        ModelRuntimeReferenceClass::Instance, "instance-copy");
    const auto warm_only = tracker.find(mesh);
    passed &= require(
        warm_only.instance_references == 0 &&
        warm_only.cache_warm_references == 1 &&
        warm_only.state == ModelRuntimeResourceState::Unreferenced,
        "Last instance deletion did not enter runtime Unreferenced state");

    tracker.set_owner_references(
        ModelRuntimeReferenceClass::PendingUpload,
        "loading-instance", resources());
    passed &= require(
        tracker.find(mesh).pending_upload_references == 1 &&
        tracker.find(mesh).state ==
            ModelRuntimeResourceState::Referenced,
        "Loading Model did not retain Pending Upload references");
    tracker.remove_owner(
        ModelRuntimeReferenceClass::PendingUpload,
        "loading-instance");
    passed &= require(
        tracker.find(mesh).pending_upload_references == 0 &&
        tracker.find(mesh).state ==
            ModelRuntimeResourceState::Unreferenced,
        "Deleting a loading Model left Pending Upload references");

    tracker.set_owner_references(
        ModelRuntimeReferenceClass::RendererInFlight,
        "frame-0", resources());
    tracker.remove_owner(
        ModelRuntimeReferenceClass::Instance, "missing-instance");
    passed &= require(
        tracker.find(mesh).renderer_in_flight_references == 1 &&
        tracker.find(mesh).state ==
            ModelRuntimeResourceState::Referenced,
        "In-flight GPU resource became Unreferenced before Fence completion");
    tracker.remove_owner(
        ModelRuntimeReferenceClass::RendererInFlight, "frame-0");
    passed &= require(
        tracker.find(mesh).state ==
            ModelRuntimeResourceState::Unreferenced,
        "Fence completion did not release Renderer In-Flight reference");

    tracker.set_owner_references(ModelRuntimeReferenceClass::Preview,"thumbnail",resources());
    passed &= require(tracker.find(mesh).preview_references==1 &&
        tracker.find(mesh).runtime_reference_count()==0 && tracker.find(mesh).instance_references==0,
        "Preview references leaked into Active Model runtime demand");
    tracker.remove_owner(ModelRuntimeReferenceClass::Preview,"thumbnail");
    passed &= require(tracker.find(mesh).state==ModelRuntimeResourceState::Unreferenced,
        "Preview retirement left references behind");
    return passed ? 0 : 1;
}
