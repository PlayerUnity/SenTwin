#include "VulkanEnvironmentSystem.h"
#include "VulkanTextureSystem.h"
#include "../../assets/AssetManager.h"
#include "../../assets/texture/DefaultTextureAssets.h"
#include "../../VulkanBufferUtils.h"
#include "../../core/Log.h"
#include <cstring>

namespace sentwin::rhi::vulkan {
VulkanEnvironmentSystem::~VulkanEnvironmentSystem(){cleanup();}
VulkanEnvironmentSystem::State VulkanEnvironmentSystem::state() const {
    if(requested_uuid_.empty())return State::NotConfigured;
    if(!diagnostic_.empty())return missing_?State::Missing:State::Failed;
    if(!requested_ || prepared_ || future_.valid() || !active_.complete())return State::Loading;
    return State::Ready;
}
const char* VulkanEnvironmentSystem::state_label() const {
    switch(state()) {
        case State::NotConfigured:return "Not configured";
        case State::Loading:return "Loading";
        case State::Ready:return "Ready";
        case State::Missing:return "Missing";
        case State::Failed:return "Failed";
    }
    return "";
}
void VulkanEnvironmentSystem::initialize(VkPhysicalDevice physical,VkDevice device,size_t images) {
    cleanup();device_=device;
    try {for(auto& view:slots_){view.resize(images);for(auto& slot:view){
        create_vulkan_buffer(physical,device,sizeof(EnvironmentUniform),VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,slot.buffer,slot.memory);
        check_vk(vkMapMemory(device,slot.memory,0,sizeof(EnvironmentUniform),0,&slot.mapped),"Environment uniform mapping");
        std::memcpy(slot.mapped,&slot.last,sizeof(slot.last));
    }}}catch(...){cleanup();throw;}
}
void VulkanEnvironmentSystem::cleanup() {
    if(cancelled_)cancelled_->store(true);
    if(future_.valid())future_.wait();future_={};prepared_.reset();
    for(auto& view:slots_){for(auto& slot:view){slot.pins={};if(slot.mapped)vkUnmapMemory(device_,slot.memory);
        if(slot.buffer)vkDestroyBuffer(device_,slot.buffer,nullptr);if(slot.memory)vkFreeMemory(device_,slot.memory,nullptr);}view.clear();}
    active_={};fallback_={};active_asset_={};project_uuid_.clear();requested_uuid_.clear();scope_=0;lifetime_=0;registry_generation_=0;
    requested_=missing_=false;diagnostic_.clear();device_={};
}
void VulkanEnvironmentSystem::update(AssetManager& assets,VulkanTextureSystem& textures,uint64_t scope,uint64_t lifetime,const scene::EnvironmentLightingSettings& settings) {
    const auto fail=[&](std::string error,bool missing=false){missing_=missing;diagnostic_=std::move(error);active_={};active_asset_={};prepared_.reset();SENTWIN_WARN("Environment unavailable: {}",diagnostic_);};
    const auto& project=assets.project_context();
    const auto registry_generation=assets.artifact_registry_generation();
    if(project.project_uuid!=project_uuid_ || scope!=scope_ || lifetime!=lifetime_ || settings.environment_uuid!=requested_uuid_ || registry_generation!=registry_generation_) {
        if(cancelled_)cancelled_->store(true);
        if(scope!=scope_ || lifetime!=lifetime_ || project.project_uuid!=project_uuid_){active_={};active_asset_={};}
        if(settings.environment_uuid.empty()){active_={};active_asset_={};}
        project_uuid_=project.project_uuid;requested_uuid_=settings.environment_uuid;registry_generation_=registry_generation;
        scope_=scope;lifetime_=lifetime;++generation_;prepared_.reset();requested_=missing_=false;diagnostic_.clear();
    }
    if(active_.complete()) {
        const AssetHandle* ids[]{&active_asset_.radiance,&active_asset_.diffuse,&active_asset_.specular,&active_asset_.brdf_lut};
        for(const auto* id:ids)textures.request_environment_texture(*id);
    }
    if(future_.valid() && future_.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
        auto result=future_.get();
        if(result.generation==generation_) {
            if(!result.error.empty()){fail(std::move(result.error),result.missing);}
            else {
                bool admitted=true;
                for(const auto& texture:result.textures)if(!textures.register_texture(texture)){
                    fail("Environment upload admission failed: "+texture->handle.uuid);admitted=false;break;}
                if(admitted)prepared_=std::move(result);
            }
        }
    }
    if(prepared_) {
        EnvironmentImages candidate;const auto refs=prepared_->asset.dependencies();
        for(const auto& ref:refs)if(textures.environment_texture_failed(ref)){
            fail("Environment GPU upload failed: "+ref.uuid);break;}
        if(!prepared_)return;
        // Remap Artifact role order [radiance,diffuse,specular,LUT] to shader order.
        const size_t order[]{1,2,3,0};
        for(size_t i=0;i<4;++i)candidate.textures[i]=textures.request_environment_texture(refs[order[i]]);
        candidate.specular_mips=prepared_->textures[2]->mip_count;
        if(candidate.complete()){active_=std::move(candidate);active_asset_=prepared_->asset;prepared_.reset();diagnostic_.clear();}
    }
    if(requested_ || future_.valid() || settings.environment_uuid.empty())return;
    requested_=true;
    const auto* row=assets.artifact_registry().find_by_uuid(settings.environment_uuid);
    if(!row || row->missing || row->type!=assets::AssetType::Environment) {
        fail("Environment UUID is missing or not an Environment Artifact: "+settings.environment_uuid,!row||row->missing);return;
    }
    const auto root=project.artifact_root();const auto path=root/row->relative_path;
    std::map<std::string,std::filesystem::path> paths;
    // Reuse the existing dependency index; copy FOUR path identities, not the
    // historical Registry. Worker still validates the actual root and payloads.
    const auto dependencies=assets.persistent_artifact_registry().dependencies(settings.environment_uuid);
    if(dependencies.size()!=4){fail("Environment dependency index unavailable; Registry verification required");return;}
    for(const auto& id:dependencies)if(const auto* entry=assets.artifact_registry().find_by_uuid(id);entry && entry->type==assets::AssetType::Texture && !entry->missing)paths.emplace(id,root/entry->relative_path);
    cancelled_=std::make_shared<std::atomic_bool>(false);auto cancelled=cancelled_;const auto generation=generation_;const auto uuid=settings.environment_uuid;
    ++preparations_started_;
    try {future_=std::async(std::launch::async,[path,paths=std::move(paths),cancelled,generation,uuid]() {
        CpuResult out;out.generation=generation;
        const auto require_file=[&](const std::filesystem::path& file,const std::string& description) {
            std::error_code ec;const auto status=std::filesystem::status(file,ec);
            if(status.type()==std::filesystem::file_type::not_found) {
                out.missing=true;throw std::runtime_error(description+" file is missing");
            }
            if(ec || !std::filesystem::is_regular_file(status))
                throw std::runtime_error(description+" is not a readable regular file");
        };
        try {
            if(cancelled->load())throw std::runtime_error("Cancelled");
            require_file(path,"Environment "+uuid);
            if(!assets::ModelArtifactReader::read(path,out.asset,&out.error)||out.asset.handle.uuid!=uuid)throw std::runtime_error("Invalid Environment Artifact: "+out.error);
            const auto refs=out.asset.dependencies();
            for(size_t i=0;i<4;++i) {
                if(cancelled->load())throw std::runtime_error("Cancelled");
                auto found=paths.find(refs[i].uuid);
                if(found==paths.end()){out.missing=true;throw std::runtime_error("Environment texture dependency missing: "+refs[i].uuid);}
                require_file(found->second,"Environment texture "+refs[i].uuid);
                std::error_code ec;if(std::filesystem::file_size(found->second,ec)>8ull*1024*1024||ec)throw std::runtime_error("Environment texture exceeds 8 MiB or cannot be read");
                auto texture=std::make_shared<assets::TextureAsset>();
                if(!assets::ModelArtifactReader::read(found->second,*texture,&out.error)||texture->handle!=refs[i]||!assets::validate_environment_texture(out.asset,*texture,&out.error))
                    throw std::runtime_error("Invalid Environment texture: "+out.error);
                out.textures[i]=std::move(texture);
            }
        }catch(const std::exception& e){out.error=e.what();out.textures={};}
        return out;
    });}catch(const std::exception& e){fail(e.what());}
}
void VulkanEnvironmentSystem::write_slot(size_t view,size_t image,VkDescriptorSet set,const scene::EnvironmentLightingSettings& settings,VulkanTextureSystem& textures,
    bool neutral_scene_preview) {
    auto& slot=slots_.at(view).at(image);
    auto pins=active_;
    if(!pins.complete()) {
        if(!fallback_.complete()) {
            auto cube=textures.request_environment_texture({assets::default_texture_uuid(assets::DefaultTextureKind::EnvironmentCube)});
            auto lut=textures.request_environment_texture({assets::default_texture_uuid(assets::DefaultTextureKind::Emissive)});
            fallback_.textures={cube,cube,lut,cube};fallback_.specular_mips=1;
        }
        pins=fallback_;
    }
    if(!pins.complete())throw std::runtime_error("Environment fallback images are not resident");
    const auto value=environment_uniform(settings,active_.complete(),pins.specular_mips,neutral_scene_preview);
    if(!slot.written || slot.pins.textures!=pins.textures) {
        write_environment_binding(device_,set,{slot.buffer,0,sizeof(value)},pins.descriptors());slot.pins=std::move(pins);slot.written=true;
    }
    if(std::memcmp(&slot.last,&value,sizeof(value))!=0){std::memcpy(slot.mapped,&value,sizeof(value));slot.last=value;}
}
} // namespace sentwin::rhi::vulkan
