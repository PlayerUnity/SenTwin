#include "editor/MaterialAssetEditCoordinator.h"
#include "editor/MaterialTextureReference.h"
#include "assets/MaterialAssetSerializer.h"
#include "editor/preview/MaterialPreviewProfile.h"
#include <iostream>
#include <limits>

using namespace sentwin::editor;
namespace a=sentwin::assets;
namespace p=sentwin::editor::preview;
namespace {
void check(bool value,const char* why){if(!value)throw std::runtime_error(why);}
::MaterialAsset material(){::MaterialAsset m;m.handle.uuid="material-a";m.name="Material";return m;}
AssetInspectorMaterialEdit intent(const ::MaterialAsset& value,uint32_t control=1){
    AssetInspectorMaterialEdit e;e.value=value;e.activated_control=control;return e;
}
void edits(){
    MaterialAssetEditCoordinator c;auto m=material();std::string error;unsigned saves=0;
    bool fail=false,renamed=false;
    const auto save=[&](bool rename,std::string& reason){++saves;renamed=rename;if(fail)reason="read only";return !fail;};
    auto e=intent(m);check(c.apply(e,m,save,error)&&saves==0,"activation must not save");
    e.activated_control=0;e.changed=true;e.changed_control=1;
    for(float rough:{.3f,.4f,.7f}){e.value.material.roughness=rough;check(c.apply(e,m,save,error),"continuous preview");}
    check(saves==0&&m.material.roughness==.7f,"continuous input wrote disk");
    e.changed=false;e.commit=true;e.commit_control=1;
    check(c.apply(e,m,save,error)&&saves==1&&!c.find(m.handle.uuid),"one commit for continuous input");
    e=intent(m);c.apply(e,m,save,error);e.activated_control=0;e.commit=true;
    check(c.apply(e,m,save,error)&&saves==1,"unchanged activation saved");
    const auto before=m;e=intent(m,2);e.changed=true;e.changed_control=2;e.value.opacity=.2f;
    c.apply(e,m,save,error);auto stale=e;stale.cancel=true;stale.cancel_control=1;
    c.apply(stale,m,save,error);check(m.opacity==.2f,"old control cancelled current field");
    e.cancel=true;e.cancel_control=2;c.apply(e,m,save,error);
    check(MaterialAssetSerializer::same_content(m,before)&&saves==1&&!c.find(m.handle.uuid),"Escape did not restore Before");
    e=intent(m,3);e.changed=true;e.changed_control=3;e.value.material.metallic=.9f;c.apply(e,m,save,error);
    auto other=material();other.handle.uuid="material-b";auto next=intent(other);
    check(!c.apply(next,other,save,error)&&other.material.metallic==0,"cross asset active edit accepted");
    const auto cancelled=c.cancel_active();check(cancelled&&cancelled->handle.uuid==m.handle.uuid,"switch must cancel previous active edit");m=*cancelled;
    e=intent(m,1);e.changed=true;e.changed_control=1;e.value.name="Renamed";c.apply(e,m,save,error);
    e=intent(m,4);e.commit=true;e.commit_control=1;e.finish_renaming=true;c.apply(e,m,save,error);
    check(saves==2&&renamed&&c.find(m.handle.uuid)->control==4,"cross field did not finish name first");
    c.cancel_active();
    fail=true;e=intent(m,5);e.changed=true;e.changed_control=5;e.value.opacity=.4f;e.commit=true;e.commit_control=5;
    check(!c.apply(e,m,save,error)&&c.find(m.handle.uuid)&&m.opacity==.4f,"save failure lost draft");
    const auto failed_saves=saves;
    e=intent(m,6);c.apply(e,m,save,error);e.activated_control=0;e.commit=true;e.commit_control=6;c.apply(e,m,save,error);
    check(saves==failed_saves&&c.find(m.handle.uuid)->error=="read only","unchanged field retried a failed save");
    e=intent(m,6);c.apply(e,m,save,error);e.activated_control=0;e.changed=true;e.changed_control=6;e.value.opacity=.8f;c.apply(e,m,save,error);
    const auto restored=c.cancel_active();check(restored&&restored->opacity==.4f&&c.find(m.handle.uuid)->error=="read only","cancel lost failed draft/error");m=*restored;
    fail=false;e=intent(m);e.activated_control=0;e.commit=e.explicit_save=true;
    check(c.apply(e,m,save,error)&&!c.find(m.handle.uuid),"explicit retry did not save pending draft");
    e=intent(m);e.value.handle.uuid="wrong";check(!c.apply(e,m,save,error),"identity spoof accepted");
    e=intent(m);e.changed=true;e.changed_control=1;e.value.material.roughness=std::numeric_limits<float>::quiet_NaN();
    const auto valid_before=m;
    check(!c.apply(e,m,save,error)&&MaterialAssetSerializer::same_content(m,valid_before)&&!c.find(m.handle.uuid),
        "invalid preview reached shared display or created a transaction");
}
void history(){
    MaterialAssetEditCoordinator c;auto m=material();auto other=m;other.handle.uuid="material-b";
    std::string error;unsigned saves=0;bool fail=false;
    const auto save=[&](bool,std::string& reason){++saves;if(fail)reason="Read Only";return !fail;};
    const auto replay=[&](::MaterialAsset& value,MaterialHistoryAction action){
        AssetInspectorMaterialEdit e;e.value=value;e.history_action=action;e.history_revision=c.history(value.handle.uuid).revision;
        return c.apply(e,value,save,error);
    };
    const auto discrete=[&](::MaterialAsset& value,::MaterialAsset next,uint32_t control=3,bool rename=false){
        auto e=intent(next,control);e.changed=e.commit=true;e.changed_control=e.commit_control=control;e.finish_renaming=rename;
        return c.apply(e,value,save,error);
    };
    const auto original=m;
    auto gesture=intent(m,4);check(c.apply(gesture,m,save,error),"history gesture begin");
    gesture.activated_control=0;gesture.changed=true;gesture.changed_control=4;
    for(float r:{.2f,.28f,.7f}) {
        gesture.value.material.roughness=r;
        check(c.apply(gesture,m,save,error)&&m.material.roughness==r&&!c.history(m.handle.uuid).undo&&!saves,"drag records no intermediate step");
    }
    gesture.changed=false;gesture.commit=true;gesture.commit_control=4;
    check(c.apply(gesture,m,save,error)&&saves==1,"drag gesture did not finish once");
    AssetInspectorMaterialEdit expired;expired.value=m;expired.history_action=MaterialHistoryAction::Undo;expired.history_revision=c.history(m.handle.uuid).revision;
    check(replay(m,MaterialHistoryAction::Undo)&&MaterialAssetSerializer::same_content(m,original)&&!c.history(m.handle.uuid).undo,"one undo returns full drag to Before");
    check(!c.apply(expired,m,save,error)&&saves==2,"stale history ticket applied");
    check(replay(m,MaterialHistoryAction::Redo)&&m.material.roughness==.7f,"drag redo lost last sample");
    check(discrete(m,m)&&saves==3,"unchanged discrete action wrote a new step");

    auto rich=m;rich.material.base_color={.11f,.22f,.33f};rich.material.metallic=.8f;rich.opacity=.65f;
    rich.emissive_color={3,2,1};rich.emissive_intensity=10;rich.alpha_mode=a::AlphaMode::Mask;rich.alpha_cutoff=.7f;
    rich.double_sided=true;rich.use_vertex_colors=false;rich.normal_scale=2.4f;rich.occlusion_strength=.42f;
    a::MaterialTextureBinding binding;binding.texture_ref.uuid="texture-now-missing";binding.texcoord_set=1;binding.uv_transform[2][0]=.33f;
    rich.textures={binding};check(discrete(m,rich),"rich author values commit");
    auto replacement=m;replacement.textures[0].texture_ref.uuid="texture-replacement";
    check(discrete(m,replacement,100),"replace texture");
    auto cleared=m;cleared.textures.clear();check(discrete(m,cleared,100),"clear texture");
    auto renamed=m;renamed.name="Renamed separately";check(discrete(m,renamed,1,true),"rename outside content history");
    check(replay(m,MaterialHistoryAction::Undo)&&m.textures==replacement.textures&&m.name==renamed.name,"undo clear preserves rename");
    check(replay(m,MaterialHistoryAction::Undo)&&m.textures==rich.textures&&m.textures[0].texture_ref.uuid=="texture-now-missing","undo replacement restores exact Missing UUID and UV");
    check(replay(m,MaterialHistoryAction::Undo)&&m.textures.empty()&&m.normal_scale==1&&m.occlusion_strength==1&&m.emissive_intensity==0,"rich undo resets authored fields");
    auto other_after=other;other_after.opacity=.5f;check(discrete(other,other_after),"second material history");
    check(replay(other,MaterialHistoryAction::Undo)&&c.history(m.handle.uuid).redo&&c.history(other.handle.uuid).redo,"two distinct redo branches");
    rich.name=renamed.name;
    check(replay(m,MaterialHistoryAction::Redo)&&MaterialAssetSerializer::same_content(m,rich),"rich redo roundtrip");
    fail=true;
    check(!replay(m,MaterialHistoryAction::Undo)&&c.find(m.handle.uuid)&&m.normal_scale==1&&c.history(m.handle.uuid).redo,"failed replay must leave target and new cursor");
    const auto failed_revision=c.history(m.handle.uuid).revision;
    auto cancel=intent(m,6);cancel.changed=true;cancel.changed_control=6;cancel.value.opacity=.8f;
    check(c.apply(cancel,m,save,error),"edit on failed draft");
    cancel.cancel=true;cancel.cancel_control=6;check(c.apply(cancel,m,save,error)&&c.find(m.handle.uuid)->error=="Read Only"&&c.history(m.handle.uuid).redo&&c.history(m.handle.uuid).revision>failed_revision,"Escape preserves confirmed branch, draft and failed save");
    fail=false;
    auto branch=m;branch.opacity=.2f;check(discrete(m,branch)&&!c.history(m.handle.uuid).redo&&c.history(other.handle.uuid).redo,"new edit clears this redo only");
    for(unsigned n=0;n<MaterialAssetEditCoordinator::max_steps+6;++n) {
        branch=m;branch.alpha_cutoff=n%2?.17f:.876f;check(discrete(m,branch),"bounded append");
    }
    unsigned count=0;
    while(c.history(m.handle.uuid).undo){check(replay(m,MaterialHistoryAction::Undo),"bounded undo");++count;}
    check(count==MaterialAssetEditCoordinator::max_steps,"per-asset history cap");
    for(unsigned n=0;n<MaterialAssetEditCoordinator::max_tracks+1;++n) {
        auto next=original;next.handle.uuid="independent-"+std::to_string(n);auto changed=next;changed.opacity=.9f;
        check(discrete(next,changed),"project history track cap");
    }
    check(!c.history("independent-0").undo&&!c.history(other.handle.uuid).redo,"least-recent clean track was not trimmed");
    c.clear();check(!c.history("independent-128").undo&&!c.find(m.handle.uuid),"scope reset leaves no prior history");
    const std::string large_source(900*1024,'x');
    for(unsigned n=0;n<12;++n)check(c.remember_source("large-"+std::to_string(n),large_source),"source anchor within shared byte cap");
    check(c.source_version("large-11")&&!c.source_version("large-0"),"anchor bytes are charged to project history budget");
    check(!c.remember_source("too large",std::string(MaterialAssetEditCoordinator::max_history_bytes,'x')),"over-cap single source accepted");
}
void textures(){
    MaterialTextureChoice choice{"texture","Texture","Library/texture.texture","project",7,a::AssetType::Texture,false,true,{}};
    auto meta=std::make_shared<p::TexturePreviewMetadata>();meta->color_space=a::ColorSpace::Srgb;meta->source_format=a::PixelFormat::Rgba8Srgb;
    p::AssetPreviewQueryResult q;q.state=p::AssetPreviewState::Ready;q.metadata_payload=meta;
    const auto state=[&](a::MaterialTextureSemantic s,const MaterialTextureChoice* c,const std::optional<p::AssetPreviewQueryResult>& query){return material_texture_status("project",7,s,c,query).state;};
    check(MaterialTextureStatus{}.state==MaterialTextureState::None,"empty slot state");
    check(state(a::MaterialTextureSemantic::BaseColor,nullptr,q)==MaterialTextureState::Missing,"unregistered UUID state");
    check(state(a::MaterialTextureSemantic::BaseColor,&choice,{})==MaterialTextureState::Loading,"pending metadata state");
    check(state(a::MaterialTextureSemantic::BaseColor,&choice,q)==MaterialTextureState::Ready,"color artifact not ready");
    check(state(a::MaterialTextureSemantic::Normal,&choice,q)==MaterialTextureState::Failed,"sRGB data map accepted");
    meta->color_space=a::ColorSpace::Linear;meta->source_format=a::PixelFormat::Rgba8Unorm;
    for(auto s:{a::MaterialTextureSemantic::Normal,a::MaterialTextureSemantic::Metallic,a::MaterialTextureSemantic::Roughness,a::MaterialTextureSemantic::MetallicRoughness,a::MaterialTextureSemantic::Occlusion})
        check(state(s,&choice,q)==MaterialTextureState::Ready,"linear data map rejected");
    check(state(a::MaterialTextureSemantic::Emissive,&choice,q)==MaterialTextureState::Failed,"linear emissive accepted");
    choice.missing=true;check(state(a::MaterialTextureSemantic::Normal,&choice,q)==MaterialTextureState::Missing,"missing state");choice.missing=false;
    choice.runtime_artifact=false;check(state(a::MaterialTextureSemantic::Normal,&choice,q)==MaterialTextureState::Failed,"source image treated as runtime artifact");choice.runtime_artifact=true;
    choice.project_token++;check(state(a::MaterialTextureSemantic::Normal,&choice,q)==MaterialTextureState::Failed,"old Project token accepted");choice.project_token--;
    choice.type=a::AssetType::Model;check(state(a::MaterialTextureSemantic::Normal,&choice,q)==MaterialTextureState::Failed,"wrong asset type accepted");choice.type=a::AssetType::Texture;
    q.state=p::AssetPreviewState::Failed;check(state(a::MaterialTextureSemantic::Normal,&choice,q)==MaterialTextureState::Failed,"failed state");q.state=p::AssetPreviewState::Ready;
    q.state=p::AssetPreviewState::Failed;q.error.type=p::AssetPreviewErrorType::ArtifactMissing;
    check(state(a::MaterialTextureSemantic::Normal,&choice,q)==MaterialTextureState::Missing,"missing file misclassified as parse failure");
    q.error.type=p::AssetPreviewErrorType::DecodeFailed;
    check(state(a::MaterialTextureSemantic::Normal,&choice,q)==MaterialTextureState::Failed,"corrupt texture misclassified as missing");
    q.error={};q.state=p::AssetPreviewState::Ready;
    meta->source_fallback=true;check(state(a::MaterialTextureSemantic::Normal,&choice,q)==MaterialTextureState::Failed,"source fallback accepted");meta->source_fallback=false;
    MaterialTextureDrag drag{"texture","Assets/a.png","project",7,32};
    check(material_texture_drop(drag.path.c_str(),drag.path.size()+1,32,&drag,"project",7)=="texture","valid drag rejected");
    check(!material_texture_drop(drag.path.c_str(),drag.path.size()+1,33,&drag,"project",7),"wrong drag source accepted");
    check(!material_texture_drop(drag.path.c_str(),drag.path.size(),32,&drag,"project",7),"unterminated payload accepted");
    check(!material_texture_drop(drag.path.c_str(),drag.path.size()+1,32,&drag,"project",8),"expired drag accepted");
}
void fields(){
    auto m=material();m.opacity=.3f;m.alpha_mode=a::AlphaMode::Mask;m.double_sided=true;m.emissive_intensity=1;
    for(auto s:{a::MaterialTextureSemantic::BaseColor,a::MaterialTextureSemantic::Normal,a::MaterialTextureSemantic::MetallicRoughness,a::MaterialTextureSemantic::Occlusion,a::MaterialTextureSemantic::Emissive}){
        a::MaterialTextureBinding b;b.semantic=s;b.texture_ref.uuid="texture";b.texcoord_set=1;b.uv_transform[2][0]=.2f;b.uv_transform[0][1]=.3f;m.textures.push_back(b);
    }
    check(MaterialAssetSerializer::validate(m),"supported fields rejected");
    auto key=p::AssetPreviewKey{"project","material",1,p::AssetPreviewType::Material,128,128};
    key.preview_settings_generation=p::material_preview_profile_generation();
    auto old=key;key.preview_settings_generation=p::material_preview_profile_generation(2);
    check(key!=old,"environment generation missing from Preview Key");
    key=old;key.preview_settings_generation=p::material_preview_profile_generation(1,sentwin::scene::ToneMapping::FilmicFit,1);
    check(key!=old,"display configuration missing from Preview Key");
    const auto cpu=material_surface_data(m);check(cpu.base_color.a==m.opacity&&cpu.double_sided&&cpu.textures==m.textures&&cpu.emissive==glm::vec3(1),"runtime mapping lost fields");
    for(int n=0;n<7;++n){auto invalid=m;
        if(n==0)invalid.opacity=std::numeric_limits<float>::quiet_NaN();
        if(n==1)invalid.alpha_mode=static_cast<a::AlphaMode>(99);
        if(n==2)invalid.textures[0].texcoord_set=2;
        if(n==3)invalid.textures[0].strength=.5f;
        if(n==4)invalid.textures[0].channels.red=a::TextureComponent::Blue;
        if(n==5)invalid.textures.push_back(invalid.textures[0]);
        if(n==6){auto b=invalid.textures[0];b.semantic=a::MaterialTextureSemantic::Metallic;invalid.textures.push_back(b);}
        check(!MaterialAssetSerializer::validate(invalid),"unsupported field accepted");
    }
}
}
int main(){try{edits();history();textures();fields();std::cout<<"Material content history, limits, edit boundaries and texture references passed\n";return 0;}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
