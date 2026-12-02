#include "editor/ModelAssetDrop.h"
#include "editor/ModelAssetDropRegistry.h"
#include <glm/gtc/matrix_transform.hpp>
#include <cstdlib>
#include <iostream>
#include <limits>
using namespace sentwin::editor;
void check(bool value,const char* message) {
    if(!value) { std::cerr<<"Model drop: "<<message<<'\n'; std::exit(1); }
}
bool near(glm::vec3 a,glm::vec3 b) { return glm::length(a-b)<0.001f; }
int main() {
    // FBX sources are absent from ordinary AssetRegistry. Reproduce that case.
    using namespace sentwin::assets;
    const std::filesystem::path root="E:/Project/Assets";
    std::map<std::string,PersistentArtifactEntry> artifacts;
    PersistentArtifactEntry model;
    model.uuid="model-artifact-uuid"; model.type=AssetType::Model;
    model.source_path=std::filesystem::u8path("Model/中文 空格.fbx");
    artifacts.emplace(model.uuid,model);
    check(resolve_model_drop_source(model.uuid,artifacts,root)==root/model.source_path,
        "FBX absent from ordinary AssetRegistry must still be draggable");
    artifacts.at(model.uuid).source_path="Moved/renamed.obj";
    check(resolve_model_drop_source(model.uuid,artifacts,root)==root/"Moved/renamed.obj","UUID follows moved model source");
    for(auto state:{ArtifactLifecycleState::Deleting,ArtifactLifecycleState::Deleted,
        ArtifactLifecycleState::SourceMissing,ArtifactLifecycleState::ArtifactMissing,ArtifactLifecycleState::ImportFailed}) {
        artifacts.at(model.uuid).state=state;
        check(!resolve_model_drop_source(model.uuid,artifacts,root),"unavailable model rejected");
    }
    artifacts.at(model.uuid)=model;
    artifacts.at(model.uuid).type=AssetType::Mesh;
    check(!resolve_model_drop_source(model.uuid,artifacts,root),"Mesh UUID is not a Model UUID");
    artifacts.at(model.uuid)=model;
    artifacts.at(model.uuid).source_path="../outside.fbx";
    check(!resolve_model_drop_source(model.uuid,artifacts,root),"source mapping cannot escape project Assets");
    check(!resolve_model_drop_source("missing",artifacts,root),"unknown UUID rejected");
    auto payload=make_model_asset_drag("Project A",7,"source-model-uuid");
    check(bool(payload),"stable source payload");
    check(bool(read_model_asset_drag(&*payload,sizeof(*payload),"Project A",7)),"valid identity");
    check(!read_model_asset_drag(&*payload,sizeof(*payload),"Project B",7),"project isolation");
    check(!read_model_asset_drag(&*payload,sizeof(*payload),"Project A",8),"expired project generation");
    check(!read_model_asset_drag(&*payload,sizeof(*payload),"Project A",7,9),"scene switch cancels old drag");
    check(!read_model_asset_drag(&*payload,sizeof(*payload)-1,"Project A",7),"truncated payload");
    auto bad=*payload; bad.source.fill('x');
    check(!read_model_asset_drag(&bad,sizeof(bad),"Project A",7),"unterminated payload");
    check(!make_model_asset_drag("Project A",7,""),"missing source rejected");
    check(!make_model_asset_drag("Project A",7,std::string(128,'x')),"oversized identity rejected");
    const auto parent=GameObjectId::from_string("parent"),target=GameObjectId::from_string("target");
    sentwin::scene::GameObjectHierarchyLocation location; location.parent_id=parent; location.sibling_index=3;
    auto above=model_hierarchy_drop_location(target,location,2,9,HierarchyReparentDropZone::Above);
    auto below=model_hierarchy_drop_location(target,location,2,9,HierarchyReparentDropZone::Below);
    auto onto=model_hierarchy_drop_location(target,location,2,9,HierarchyReparentDropZone::Onto);
    auto root_drop=model_hierarchy_drop_location({},location,2,9,HierarchyReparentDropZone::RootEnd);
    check(above.parent==parent&&above.index==3,"insert above");
    check(below.parent==parent&&below.index==4,"insert below does not compensate as reparent does");
    check(onto.parent==target&&onto.index==2,"new child, not model replacement");
    check(!root_drop.parent.valid()&&root_drop.index==9,"blank hierarchy creates root");
    auto ray=model_drop_ray(glm::mat4(1),{0.5f,0.5f});
    check(ray&&near(ray->origin,{0,0,0})&&near(ray->direction,{0,0,1}),"screen coordinates converted to ray");
    check(!model_drop_ray(glm::mat4(1),{-0.1f,0.5f}),"outside viewport rejected");
    check(!model_drop_ray(glm::mat4(0),{0.5f,0.5f}),"singular camera safe");
    check(!model_drop_ray(glm::mat4(1),{std::numeric_limits<float>::quiet_NaN(),0}),"NaN cursor rejected");
    check(near(model_drop_fallback({{0,5,0},{0,-1,0}}),{0,0,0}),"ground placement");
    check(near(model_drop_fallback({{0,5,0},{0,0,1}}),{0,5,10}),"parallel ground camera fallback");
    check(near(model_drop_fallback({{0,5,0},{0,1,0}}),{0,15,0}),"behind-camera ground ignored");
    std::cout<<"Model asset drag identity, hierarchy placement and ray tests passed\n";
}
