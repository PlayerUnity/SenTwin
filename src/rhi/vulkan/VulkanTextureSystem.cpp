#include "VulkanTextureSystem.h"

#include "../../assets/AssetManager.h"
#include "../../assets/artifact/ModelArtifact.h"
#include "../../assets/texture/DefaultTextureAssets.h"
#include "../../core/Log.h"
#include "../../core/FrameDiagnostics.h"
#include "../../VulkanBufferUtils.h"

#include <algorithm>
#include <cstring>
#include <iomanip>
#include <sstream>
#include <thread>

namespace nexus::rhi::vulkan {
namespace {

constexpr uint64_t kDescriptorCooldownFrames = 300;

void set_error(std::string* error, const std::string& message) {
    if (error) *error = message;
}

std::string artifact_hash_string(
    const std::array<uint8_t, 32>& hash) {
    std::ostringstream stream;
    stream << std::hex << std::setfill('0');
    for (uint8_t byte : hash)
        stream << std::setw(2) << static_cast<uint32_t>(byte);
    return stream.str();
}

VulkanMaterialGpuUvData material_uv_data(
    const VulkanMaterialTextureDemand& demand) {
    VulkanMaterialGpuUvData result;
    for (size_t index = 0;
         index < kMaterialTextureSemanticCount;
         ++index) {
        result.transforms[index] =
            glm::mat4(demand.uv_transforms[index]);
        const uint32_t texcoord_set =
            demand.texcoord_sets[index] == 1 ? 1u : 0u;
        if (index < 4)
            result.texcoord_sets_0[index] = texcoord_set;
        else
            result.texcoord_sets_1[index - 4] = texcoord_set;
    }
    return result;
}

uint64_t material_uv_hash(
    const VulkanMaterialGpuUvData& data) {
    const auto* bytes =
        reinterpret_cast<const uint8_t*>(&data);
    uint64_t hash = 14695981039346656037ull;
    for (size_t index = 0; index < sizeof(data); ++index) {
        hash ^= bytes[index];
        hash *= 1099511628211ull;
    }
    return hash;
}

} // namespace

VulkanTextureSystem::~VulkanTextureSystem() {
    shutdown();
}

bool VulkanTextureSystem::init(
    VkPhysicalDevice physical_device,
    VkDevice device,
    GpuUploadQueue& upload_queue,
    ::AssetManager& asset_manager,
    std::string* error) {
    shutdown();
    artifact_root_ = asset_manager.project_context().artifact_root();
    if (physical_device == VK_NULL_HANDLE ||
        device == VK_NULL_HANDLE ||
        !upload_queue.accepting_uploads()) {
        set_error(error, "VulkanTextureSystem initialization is invalid");
        return false;
    }
    physical_device_ = physical_device;
    device_ = device;
    upload_queue_ = &upload_queue;
    asset_manager_ = &asset_manager;
    try {
        std::array<VkDescriptorSetLayoutBinding, 7> bindings{};
        for (uint32_t binding = 0; binding < 6; ++binding) {
            bindings[binding].binding = binding;
            bindings[binding].descriptorType =
                VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            bindings[binding].descriptorCount = 1;
            bindings[binding].stageFlags =
                VK_SHADER_STAGE_FRAGMENT_BIT;
        }
        bindings[6].binding = 6;
        bindings[6].descriptorType =
            VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        bindings[6].descriptorCount = 1;
        bindings[6].stageFlags =
            VK_SHADER_STAGE_FRAGMENT_BIT;
        VkDescriptorSetLayoutCreateInfo layout_info{};
        layout_info.sType =
            VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        layout_info.bindingCount =
            static_cast<uint32_t>(bindings.size());
        layout_info.pBindings = bindings.data();
        check_vk(
            vkCreateDescriptorSetLayout(
                device_, &layout_info, nullptr,
                &descriptor_set_layout_),
            "Failed to create Texture System descriptor layout");

        std::array<VkDescriptorPoolSize, 2> pool_sizes{{
            {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4096 * 6},
            {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 4096}}};
        VkDescriptorPoolCreateInfo pool_info{};
        pool_info.sType =
            VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        pool_info.flags =
            VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
        pool_info.maxSets = 4096;
        pool_info.poolSizeCount =
            static_cast<uint32_t>(pool_sizes.size());
        pool_info.pPoolSizes = pool_sizes.data();
        check_vk(
            vkCreateDescriptorPool(
                device_, &pool_info, nullptr, &descriptor_pool_),
            "Failed to create Texture System descriptor pool");

        using assets::DefaultTextureKind;
        for (DefaultTextureKind kind : {
                 DefaultTextureKind::BaseColor,
                 DefaultTextureKind::Normal,
                 DefaultTextureKind::Metallic,
                 DefaultTextureKind::Roughness,
                 DefaultTextureKind::Occlusion,
                 DefaultTextureKind::Emissive}) {
            const auto texture =
                assets::create_default_texture_asset(kind);
            if (!cache_texture(texture))
                throw std::runtime_error(
                    "Failed to queue default Texture: " +
                    texture->handle.uuid);
        }
        while (!pending_uploads_.empty()) {
            upload_queue_->process_frame();
            poll_uploads();
            if (!pending_uploads_.empty())
                std::this_thread::yield();
        }
        fallback_handle_ = create_material_handle({}, true);
        if (!fallback_handle_.valid())
            throw std::runtime_error(
                "Default Texture descriptor is invalid");
    } catch (const std::exception& exception) {
        set_error(error, exception.what());
        shutdown();
        return false;
    }
    NEXUS_INFO(
        "VulkanTextureSystem initialized: defaults={}, "
        "descriptorProvider=ready",
        gpu_cache_.size());
    return true;
}

void VulkanTextureSystem::shutdown() {
    if (upload_queue_) {
        cancel_uploads(
            {}, "Texture upload cancelled during Texture System shutdown");
    }
    pending_uploads_.clear();
    residency_.clear();
    if (device_ != VK_NULL_HANDLE) {
        for (const auto& [key, entry] : descriptors_) {
            (void)key;
            if (entry.uv_buffer != VK_NULL_HANDLE)
                vkDestroyBuffer(device_, entry.uv_buffer, nullptr);
            if (entry.uv_memory != VK_NULL_HANDLE)
                vkFreeMemory(device_, entry.uv_memory, nullptr);
        }
    }
    descriptors_.clear();
    descriptor_keys_.clear();
    gpu_cache_.clear();
    retired_textures_.clear();
    missing_warnings_.clear();
    ui_request_traced_.clear();
    fallback_handle_ = {};
    if (device_ != VK_NULL_HANDLE &&
        descriptor_pool_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(device_, descriptor_pool_, nullptr);
    }
    descriptor_pool_ = VK_NULL_HANDLE;
    if (device_ != VK_NULL_HANDLE &&
        descriptor_set_layout_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(
            device_, descriptor_set_layout_, nullptr);
    }
    descriptor_set_layout_ = VK_NULL_HANDLE;
    physical_device_ = VK_NULL_HANDLE;
    device_ = VK_NULL_HANDLE;
    upload_queue_ = nullptr;
    asset_manager_ = nullptr;
    frame_ = 0;
    scene_generation_ = 0;
    binding_generation_ = 1;
}

void VulkanTextureSystem::begin_shutdown() {
    cancel_uploads(
        {}, "Texture upload cancelled during Texture System shutdown");
    residency_.cancel_all();
}

void VulkanTextureSystem::begin_frame(uint64_t frame) {
    frame_ = frame;
    constexpr uint64_t kMaximumResourcesPerFrame = 16;
    constexpr uint64_t kMaximumBytesPerFrame =
        64ull * 1024ull * 1024ull;
    uint64_t frame_resources = 0;
    uint64_t frame_bytes = 0;
    for (auto iterator = retired_textures_.begin();
         iterator != retired_textures_.end() &&
         frame_resources < kMaximumResourcesPerFrame;) {
        if (iterator->release_after_frame > frame) {
            ++iterator;
            continue;
        }
        if (frame_resources > 0 &&
            frame_bytes + iterator->resident_bytes >
                kMaximumBytesPerFrame)
            break;
        frame_bytes += iterator->resident_bytes;
        ++frame_resources;
        iterator = retired_textures_.erase(iterator);
    }
    cleanup_resources_ += frame_resources;
    cleanup_bytes_ += frame_bytes;
    residency_.update();
    process_residency();
    collect_unused();
    collect_descriptors();
    residency_.begin_frame(frame);
}

void VulkanTextureSystem::notify_scene_changed(
    uint64_t scene_generation) {
    if (scene_generation_ != 0 &&
        scene_generation != scene_generation_) {
        cancel_uploads(
            {}, "Texture upload cancelled because the Scene changed");
        residency_.cancel_all();
    }
    scene_generation_ = scene_generation;
}

void VulkanTextureSystem::invalidate(
    const std::string& uuid,
    const std::string& reason) {
    if (uuid.empty()) return;
    std::erase_if(missing_warnings_, [&uuid](const std::string& key) {
        return key.starts_with(uuid + "|");
    });
    ui_request_traced_.erase(uuid);
    cancel_uploads(uuid, reason);
    retire_texture(uuid);
    residency_.invalidate(uuid);
}

bool VulkanTextureSystem::register_texture(
    const std::shared_ptr<assets::TextureAsset>& texture) {
    return cache_texture(texture);
}

bool VulkanTextureSystem::cache_texture(
    const std::shared_ptr<assets::TextureAsset>& texture) {
    if (!texture || !texture->handle.valid() ||
        !upload_queue_ || !asset_manager_)
        return false;
    if (gpu_cache_.contains(texture->handle.uuid)) {
        residency_.touch(texture->handle.uuid);
        return true;
    }
    if (std::any_of(
            pending_uploads_.begin(),
            pending_uploads_.end(),
            [&texture](const PendingUpload& pending) {
                return pending.key.uuid == texture->handle.uuid;
            }))
        return true;

    TextureResidencyKey key;
    key.uuid = texture->handle.uuid;
    key.gpu_format = static_cast<uint32_t>(texture->format);
    std::filesystem::path artifact_path;
    if (const auto relative_path =
            asset_manager_->artifact_registry()
                .relative_path_for_uuid(texture->handle.uuid)) {
        artifact_path =
            artifact_root_ /
            *relative_path;
        assets::ArtifactIdentity identity;
        std::string identity_error;
        if (assets::read_artifact_identity(
                artifact_path, identity, &identity_error)) {
            key.artifact_version =
                identity.header.format_version;
            key.content_hash =
                artifact_hash_string(identity.header.content_hash);
        }
    } else {
        key.content_hash = "runtime:" + texture->handle.uuid;
    }
    const auto existing = residency_.find(texture->handle.uuid);
    if (!existing || existing->key != key ||
        existing->state != TextureResidencyState::ReadyForUpload) {
        residency_.register_decoded(key, artifact_path, texture);
    }
    if (!residency_.mark_uploading(key)) return false;
    return enqueue_upload(key, texture);
}

bool VulkanTextureSystem::enqueue_upload(
    const TextureResidencyKey& key,
    const std::shared_ptr<assets::TextureAsset>& texture,
    std::optional<TextureEvictionRequest> eviction) {
    if (!upload_queue_ || !texture) return false;
    auto gpu_texture = std::make_shared<GpuTexture>();
    std::string error;
    auto ticket = gpu_texture->enqueue_upload(
        physical_device_, device_, *upload_queue_, *texture, &error);
    if (!ticket) {
        if (eviction) {
            const auto snapshot = residency_.find(key.uuid);
            if (snapshot) {
                residency_.mark_resident(
                    key,
                    snapshot->resident_bytes,
                    snapshot->resident_mip_count);
            }
        } else {
            residency_.mark_upload_failed(key, error);
        }
        NEXUS_WARN(
            "Texture System enqueue failed: uuid='{}': {}",
            key.uuid, error);
        return false;
    }
    pending_uploads_.push_back({
        key, texture, std::move(gpu_texture),
        std::move(ticket), std::move(eviction)});
    NEXUS_TRACE(
        "GpuTexture queued: '{}' {}x{} mips={} bytes={}",
        texture->name, texture->width, texture->height,
        texture->mip_count, texture->data.size());
    return true;
}

void VulkanTextureSystem::poll_uploads() {
    for (auto iterator = pending_uploads_.begin();
         iterator != pending_uploads_.end();) {
        PendingUpload& pending = *iterator;
        if (!pending.ticket || !pending.ticket->complete()) {
            ++iterator;
            continue;
        }
        if (pending.ticket->failed()) {
            if (pending.eviction) {
                const auto snapshot = residency_.find(pending.key.uuid);
                if (snapshot) {
                    residency_.mark_resident(
                        pending.key,
                        snapshot->resident_bytes,
                        snapshot->resident_mip_count);
                }
            } else {
                residency_.mark_upload_failed(
                    pending.key, pending.ticket->error());
            }
            NEXUS_WARN(
                "Texture GPU upload failed: uuid='{}': {}; "
                "semantic default remains active",
                pending.key.uuid, pending.ticket->error());
            iterator = pending_uploads_.erase(iterator);
            continue;
        }
        if (pending.eviction) {
            retire_texture(pending.key.uuid);
            gpu_cache_[pending.key.uuid] = pending.texture;
            ++binding_generation_;
            residency_.complete_eviction(
                *pending.eviction, pending.asset->data.size());
        } else if (residency_.mark_resident(
                       pending.key,
                       pending.asset->data.size(),
                       pending.asset->mip_count)) {
            gpu_cache_[pending.key.uuid] = pending.texture;
            ++binding_generation_;
        } else {
            NEXUS_WARN(
                "Texture System rejected stale upload: uuid='{}' "
                "timelineValue={}",
                pending.key.uuid,
                pending.ticket->timeline_value());
            iterator = pending_uploads_.erase(iterator);
            continue;
        }
        NEXUS_TRACE(
            "GpuTexture Resident: '{}' bytes={} timelineValue={}",
            pending.asset->name,
            pending.asset->data.size(),
            pending.ticket->timeline_value());
        iterator = pending_uploads_.erase(iterator);
    }
}

void VulkanTextureSystem::cancel_uploads(
    const std::string& uuid,
    const std::string& reason) {
    if (!upload_queue_) return;
    for (PendingUpload& pending : pending_uploads_) {
        if (!uuid.empty() && pending.key.uuid != uuid) continue;
        if (pending.ticket && pending.ticket->gpu_ticket) {
            upload_queue_->cancel(
                pending.ticket->gpu_ticket, reason);
        }
    }
}

void VulkanTextureSystem::retire_texture(
    const std::string& uuid,
    uint64_t resident_bytes) {
    const auto found = gpu_cache_.find(uuid);
    if (found == gpu_cache_.end()) return;
    retired_textures_.push_back({
        std::move(found->second),
        frame_ + kMaxFramesInFlight,
        resident_bytes});
    gpu_cache_.erase(found);
    ++binding_generation_;
}

void VulkanTextureSystem::process_residency() {
    poll_uploads();
    for (const auto& ready : residency_.take_ready_uploads()) {
        if (!cache_texture(ready.asset)) {
            NEXUS_WARN(
                "Texture Residency upload failed: uuid='{}'; "
                "semantic default remains active",
                ready.key.uuid);
        }
    }
}

void VulkanTextureSystem::collect_unused() {
    for (const auto& request : residency_.collect_evictions()) {
        const std::string& uuid = request.key.uuid;
        if (uuid.starts_with("texture:default-") ||
            uuid == "texture:white")
            continue;
        if (request.kind ==
            TextureEvictionKind::DropHighestDetailMip) {
            const auto source = residency_.cpu_asset(uuid);
            const auto snapshot = residency_.find(uuid);
            if (source && snapshot &&
                request.target_resident_mips > 0 &&
                request.target_resident_mips <=
                    source->mip_levels.size()) {
                auto tail =
                    std::make_shared<assets::TextureAsset>(*source);
                const size_t first =
                    source->mip_levels.size() -
                    request.target_resident_mips;
                tail->width = source->mip_levels[first].width;
                tail->height = source->mip_levels[first].height;
                tail->mip_count = request.target_resident_mips;
                tail->mip_levels.clear();
                tail->data.clear();
                for (size_t index = first;
                     index < source->mip_levels.size();
                     ++index) {
                    assets::TextureMipLevel mip =
                        source->mip_levels[index];
                    mip.mip_level =
                        static_cast<uint32_t>(index - first);
                    mip.byte_offset = tail->data.size();
                    const auto begin =
                        source->data.begin() +
                        source->mip_levels[index].byte_offset;
                    tail->data.insert(
                        tail->data.end(), begin,
                        begin +
                            source->mip_levels[index].byte_size);
                    tail->mip_levels.push_back(mip);
                }
                if (enqueue_upload(request.key, tail, request))
                    continue;
                residency_.mark_resident(
                    request.key,
                    snapshot->resident_bytes,
                    snapshot->resident_mip_count);
                continue;
            }
        }
        retire_texture(
            uuid,
            residency_.find(uuid)
                ? residency_.find(uuid)->resident_bytes : 0);
        residency_.complete_eviction(request, 0);
    }
}

void VulkanTextureSystem::collect_descriptors() {
    for (auto iterator = descriptors_.begin();
         iterator != descriptors_.end();) {
        DescriptorEntry& entry = iterator->second;
        if (entry.permanent ||
            entry.last_used_frame +
                    kDescriptorCooldownFrames +
                    kMaxFramesInFlight >=
                frame_) {
            ++iterator;
            continue;
        }
        if (entry.uv_buffer != VK_NULL_HANDLE)
            vkDestroyBuffer(device_, entry.uv_buffer, nullptr);
        if (entry.uv_memory != VK_NULL_HANDLE)
            vkFreeMemory(device_, entry.uv_memory, nullptr);
        if (entry.descriptor_set != VK_NULL_HANDLE) {
            descriptor_keys_.erase(
                reinterpret_cast<uintptr_t>(
                    entry.descriptor_set));
            vkFreeDescriptorSets(
                device_, descriptor_pool_, 1,
                &entry.descriptor_set);
        }
        iterator = descriptors_.erase(iterator);
    }
}

void VulkanTextureSystem::request_if_needed(
    const AssetHandle& texture_ref,
    const char* semantic) {
    if (!texture_ref.valid() ||
        gpu_cache_.contains(texture_ref.uuid))
        return;
    const auto snapshot = residency_.find(texture_ref.uuid);
    if (snapshot && snapshot->state == TextureResidencyState::Failed) {
        const std::string warning_key = texture_ref.uuid + "|failed";
        if (missing_warnings_.insert(warning_key).second)
            NEXUS_WARN("Texture Artifact load failed: uuid='{}' detail='{}'; default texture remains active",
                texture_ref.uuid, snapshot->error);
        return; // Reimport/invalidate, not another request every frame, retries.
    }
    if (snapshot && snapshot->state != TextureResidencyState::Unloaded)
        return;
    const auto relative_path =
        asset_manager_->artifact_registry()
            .relative_path_for_uuid(texture_ref.uuid);
    if (!relative_path) {
        const std::string warning_key =
            texture_ref.uuid + "|" + semantic;
        if (missing_warnings_.insert(warning_key).second) {
            NEXUS_WARN(
                "Missing Asset: type=Texture semantic={} uuid='{}' "
                "fallback='{}'",
                semantic, texture_ref.uuid, semantic);
        }
        return;
    }
    const std::filesystem::path artifact_path =
        artifact_root_ / *relative_path;
    assets::ArtifactIdentity identity;
    std::string error;
    if (!assets::read_artifact_identity(
            artifact_path, identity, &error)) {
        const std::string warning_key = texture_ref.uuid + "|invalid-artifact";
        if (missing_warnings_.insert(warning_key).second)
            NEXUS_WARN("Texture Artifact header invalid: uuid='{}' detail='{}'; default texture remains active",
                texture_ref.uuid, error);
        return;
    }
    residency_.request(
        {texture_ref.uuid,
         identity.header.format_version,
         artifact_hash_string(identity.header.content_hash),
         0},
        artifact_path);
}

VulkanTextureHandle VulkanTextureSystem::request_material(
    const VulkanMaterialTextureDemand& demand) {
    return create_material_handle(demand);
}

VulkanUiTextureBinding VulkanTextureSystem::request_ui_image(
    const AssetHandle& texture_ref) {
    VulkanUiTextureBinding result;
    result.generation = binding_generation_;
    if (!texture_ref.valid()) return result;
    if (!asset_manager_) {
        result.state = VulkanUiTextureState::Failed;
        return result;
    }
    const auto* source = asset_manager_->asset_registry().find_by_uuid(
        texture_ref.uuid);
    const auto* artifact = asset_manager_->artifact_registry().find_by_uuid(
        texture_ref.uuid);
    if (ui_request_traced_.insert(texture_ref.uuid).second)
        NEXUS_TRACE("Runtime UI Texture request: uuid='{}' Source={} Artifact={} ArtifactMissing={}",
            texture_ref.uuid, source != nullptr, artifact != nullptr,
            artifact ? artifact->missing : true);
    const auto valid_entry = [](const nexus::assets::AssetRegistryEntry* entry) {
        return entry && !entry->missing &&
            entry->type == nexus::assets::AssetType::Texture;
    };
    if ((!source && !artifact) ||
        ((source && (source->missing ||
            source->type != nexus::assets::AssetType::Texture)) &&
         !valid_entry(artifact))) {
        result.handle = fallback_handle_;
        result.state = VulkanUiTextureState::Missing;
        return result;
    }

    VulkanMaterialTextureDemand demand;
    demand.texture_refs[0] = texture_ref;
    result.handle = request_material(demand);
    if (const auto cpu = residency_.cpu_asset(texture_ref.uuid)) {
        result.width = cpu->width;
        result.height = cpu->height;
    }
    if (gpu_cache_.contains(texture_ref.uuid))
        result.state = VulkanUiTextureState::Ready;
    else if (missing_warnings_.contains(texture_ref.uuid + "|invalid-artifact"))
        result.state = VulkanUiTextureState::Failed;
    else if (const auto snapshot = residency_.find(texture_ref.uuid);
             snapshot && snapshot->state == TextureResidencyState::Failed)
        result.state = VulkanUiTextureState::Failed;
    else
        result.state = VulkanUiTextureState::Loading;
    result.generation = binding_generation_;
    return result;
}

void VulkanTextureSystem::touch_descriptor(
    VkDescriptorSet descriptor_set) {
    if (descriptor_set == VK_NULL_HANDLE) return;
    namespace fd = nexus::core::diagnostics;
    fd::Scope lookup_profile(fd::Stage::DescriptorLookup);
    const auto key = descriptor_keys_.find(
        reinterpret_cast<uintptr_t>(descriptor_set));
    if (key == descriptor_keys_.end()) {
        fd::count(fd::Counter::DescriptorMiss);
        return;
    }
    const auto entry = descriptors_.find(key->second);
    if (entry != descriptors_.end()) {
        fd::count(fd::Counter::DescriptorHit);
        entry->second.last_used_frame = frame_;
    } else fd::count(fd::Counter::DescriptorMiss);
}

VulkanTextureHandle VulkanTextureSystem::create_material_handle(
    const VulkanMaterialTextureDemand& demand,
    bool permanent) {
    namespace fd = nexus::core::diagnostics;
    fd::Scope material_profile(fd::Stage::MaterialBinding);
    if (!asset_manager_ || descriptor_pool_ == VK_NULL_HANDLE)
        return {};
    static constexpr std::array<const char*, 6> semantics{
        "BaseColor", "Normal", "Metallic",
        "Roughness", "Occlusion", "Emissive"};
    for (size_t index = 0; index < demand.texture_refs.size(); ++index) {
        request_if_needed(demand.texture_refs[index], semantics[index]);
        if (demand.texture_refs[index].valid())
            residency_.touch(demand.texture_refs[index].uuid);
    }

    using assets::DefaultTextureKind;
    const std::array<const char*, 6> defaults{
        assets::default_texture_uuid(DefaultTextureKind::BaseColor),
        assets::default_texture_uuid(DefaultTextureKind::Normal),
        assets::default_texture_uuid(DefaultTextureKind::Metallic),
        assets::default_texture_uuid(DefaultTextureKind::Roughness),
        assets::default_texture_uuid(DefaultTextureKind::Occlusion),
        assets::default_texture_uuid(DefaultTextureKind::Emissive)};
    std::array<std::shared_ptr<GpuTexture>, 6> textures;
    std::string key;
    for (size_t index = 0; index < textures.size(); ++index) {
        const auto found = demand.texture_refs[index].valid()
            ? gpu_cache_.find(demand.texture_refs[index].uuid)
            : gpu_cache_.end();
        const std::string resolved_uuid =
            found != gpu_cache_.end()
            ? found->first : defaults[index];
        textures[index] =
            found != gpu_cache_.end()
            ? found->second : gpu_cache_.at(defaults[index]);
        if (!key.empty()) key += '|';
        key += resolved_uuid + "@" +
            std::to_string(reinterpret_cast<uintptr_t>(
                textures[index].get()));
    }
    const VulkanMaterialGpuUvData uv_data =
        material_uv_data(demand);
    key += "|uv=" + std::to_string(material_uv_hash(uv_data));
    fd::Scope lookup_profile(fd::Stage::DescriptorLookup);
    if (const auto found = descriptors_.find(key);
        found != descriptors_.end()) {
        fd::count(fd::Counter::DescriptorHit);
        found->second.last_used_frame = frame_;
        found->second.permanent =
            found->second.permanent || permanent;
        return VulkanTextureHandle(found->second.descriptor_set);
    }
    fd::count(fd::Counter::DescriptorMiss);
    lookup_profile.finish();
    fd::Scope create_profile(fd::Stage::DescriptorCreate);

    DescriptorEntry entry;
    entry.last_used_frame = frame_;
    entry.permanent = permanent;
    VkDescriptorSetAllocateInfo allocate{};
    allocate.sType =
        VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocate.descriptorPool = descriptor_pool_;
    allocate.descriptorSetCount = 1;
    allocate.pSetLayouts = &descriptor_set_layout_;
    check_vk(
        vkAllocateDescriptorSets(
            device_, &allocate, &entry.descriptor_set),
        "Failed to allocate Texture System descriptor");
    create_vulkan_buffer(
        physical_device_, device_, sizeof(VulkanMaterialGpuUvData),
        VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
            VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
        entry.uv_buffer, entry.uv_memory);
    void* mapped = nullptr;
    check_vk(
        vkMapMemory(
            device_, entry.uv_memory, 0,
            sizeof(VulkanMaterialGpuUvData), 0, &mapped),
        "Failed to map Texture UV data");
    std::memcpy(mapped, &uv_data, sizeof(uv_data));
    vkUnmapMemory(device_, entry.uv_memory);

    std::array<VkDescriptorImageInfo, 6> image_infos{};
    std::array<VkWriteDescriptorSet, 7> writes{};
    for (uint32_t binding = 0;
         binding < textures.size();
         ++binding) {
        image_infos[binding] = {
            textures[binding]->sampler(),
            textures[binding]->image_view(),
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        writes[binding].sType =
            VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[binding].dstSet = entry.descriptor_set;
        writes[binding].dstBinding = binding;
        writes[binding].descriptorCount = 1;
        writes[binding].descriptorType =
            VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[binding].pImageInfo = &image_infos[binding];
    }
    VkDescriptorBufferInfo uv_buffer_info{
        entry.uv_buffer, 0, sizeof(VulkanMaterialGpuUvData)};
    writes[6].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[6].dstSet = entry.descriptor_set;
    writes[6].dstBinding = 6;
    writes[6].descriptorCount = 1;
    writes[6].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    writes[6].pBufferInfo = &uv_buffer_info;
    vkUpdateDescriptorSets(
        device_, static_cast<uint32_t>(writes.size()),
        writes.data(), 0, nullptr);
    fd::count(fd::Counter::DescriptorUpdate);
    const VkDescriptorSet result = entry.descriptor_set;
    descriptor_keys_.emplace(
        reinterpret_cast<uintptr_t>(result), key);
    descriptors_.emplace(std::move(key), std::move(entry));
    return VulkanTextureHandle(result);
}

VulkanTextureSystemStatistics
VulkanTextureSystem::statistics() const {
    return {
        residency_.statistics(),
        gpu_cache_.size(),
        pending_uploads_.size(),
        retired_textures_.size(),
        descriptors_.size(),
        cleanup_resources_,
        cleanup_bytes_};
}

std::vector<std::string>
VulkanTextureSystem::resident_texture_uuids() const {
    std::vector<std::string> result;
    result.reserve(gpu_cache_.size());
    for (const auto& [uuid, texture] : gpu_cache_) {
        if (!uuid.empty() && texture) result.push_back(uuid);
    }
    return result;
}

} // namespace nexus::rhi::vulkan
