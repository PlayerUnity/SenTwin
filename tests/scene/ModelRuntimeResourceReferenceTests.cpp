#include "../../src/scene/ModelRuntimeResourceReferences.h"

#include <iostream>
#include <chrono>
#include <algorithm>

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
    // A deleted large model leaves warm geometry, not active work. Retaining
    // empty Instance/Pending classes must neither traverse nor discard Warm.
    tracker.clear();
    for (int i=0;i<7161;++i) {
        const auto uuid="warm-"+std::to_string(i);
        tracker.set_owner_references(ModelRuntimeReferenceClass::CacheWarm,uuid,
            {{ModelRuntimeResourceType::Mesh,uuid}});
    }
    const auto idle_start = std::chrono::steady_clock::now();
    for (int frame=0;frame<120;++frame) {
        tracker.retain_owners(ModelRuntimeReferenceClass::Instance,{});
        tracker.retain_owners(ModelRuntimeReferenceClass::PendingUpload,{});
    }
    std::cout << "7161 Warm owners, 120 idle retention frames: "
        << std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-idle_start).count()
        << " ms\n";
    passed &= require(tracker.owner_count(ModelRuntimeReferenceClass::CacheWarm)==7161 &&
        tracker.find({ModelRuntimeResourceType::Mesh,"warm-0"}).runtime_reference_count()==0,
        "Warm geometry became Active demand after deletion");
    tracker.set_owner_references(ModelRuntimeReferenceClass::CacheWarm,"texture",
        {{ModelRuntimeResourceType::Texture,"texture"}});
    tracker.retain_owners(ModelRuntimeReferenceClass::CacheWarm,{"warm-0"},{"texture"});
    passed &= require(tracker.owner_count(ModelRuntimeReferenceClass::CacheWarm)==2 &&
        tracker.find({ModelRuntimeResourceType::Mesh,"warm-1"}).cache_warm_references==0,
        "Union retention leaked stale warm owners or discarded textures");
    // A frame lease owns identities only. Replacing an instance cannot remove
    // the old collection from another submitted frame before its fence completes.
    tracker.clear();
    const auto old_collection = ModelRuntimeResourceReferenceTracker::prepare(resources());
    const auto replacement_collection = ModelRuntimeResourceReferenceTracker::prepare(
        {{ModelRuntimeResourceType::Mesh, "mesh-new"}});
    tracker.set_prepared_owner_references(ModelRuntimeReferenceClass::Instance, "object", old_collection);
    tracker.set_prepared_owner_references(ModelRuntimeReferenceClass::RendererInFlight, "frame:0", old_collection);
    tracker.set_prepared_owner_references(ModelRuntimeReferenceClass::Instance, "object", replacement_collection);
    tracker.set_prepared_owner_references(ModelRuntimeReferenceClass::RendererInFlight, "frame:1", replacement_collection);
    passed &= require(tracker.find(mesh).instance_references == 0 &&
        tracker.find(mesh).renderer_in_flight_references == 1,
        "Replacing/Reimporting an instance retired an old submitted frame early");
    for (int frame = 0; frame < 1000; ++frame) {
        tracker.remove_owner(ModelRuntimeReferenceClass::RendererInFlight, "frame:1");
        tracker.set_prepared_owner_references(ModelRuntimeReferenceClass::RendererInFlight, "frame:1", replacement_collection);
    }
    passed &= require(tracker.find(mesh).renderer_in_flight_references == 1 &&
        tracker.find({ModelRuntimeResourceType::Mesh,"mesh-new"}).renderer_in_flight_references == 1,
        "Repeated frame submissions lost a lease or accumulated references");
    const auto merged_snapshot = tracker.snapshot();
    passed &= require(std::any_of(merged_snapshot.begin(), merged_snapshot.end(), [&](const auto& row) {
        return row.key == mesh && row.renderer_in_flight_references == 1;
    }), "Snapshot disagrees with live old-generation frame lease");
    tracker.remove_owner(ModelRuntimeReferenceClass::RendererInFlight, "frame:0");
    passed &= require(tracker.find(mesh).state == ModelRuntimeResourceState::Unreferenced,
        "Fence completion failed to release old generation");
    tracker.set_prepared_owner_references(ModelRuntimeReferenceClass::PendingUpload, "upload", old_collection);
    tracker.remove_owner(ModelRuntimeReferenceClass::PendingUpload, "upload");
    tracker.set_prepared_owner_references(ModelRuntimeReferenceClass::Instance, "undo", old_collection);
    passed &= require(tracker.find(mesh).instance_references == 1 && tracker.find(mesh).pending_upload_references == 0,
        "Cancelled upload/deletion/Undo did not restore the correct owner class");
    tracker.clear();
    passed &= require(tracker.find(mesh).runtime_reference_count() == 0 &&
        tracker.owner_count(ModelRuntimeReferenceClass::RendererInFlight) == 0,
        "Project close left submitted identities in the tracker");
    return passed ? 0 : 1;
}
