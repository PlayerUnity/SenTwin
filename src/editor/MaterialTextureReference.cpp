#include "MaterialTextureReference.h"
#include <cstring>
namespace sentwin::editor {
MaterialTextureStatus material_texture_status(const std::string& project,uint64_t token,
    assets::MaterialTextureSemantic semantic,const MaterialTextureChoice* choice,
    const std::optional<preview::AssetPreviewQueryResult>& query) {
    using State=MaterialTextureState;
    if(!choice)return {State::Missing,"Texture UUID is not registered in this Project"};
    if(choice->uuid.empty())return {State::None,{}};
    if(choice->project_uuid!=project || choice->project_token!=token || choice->type!=assets::AssetType::Texture)
        return {State::Failed,"Texture type or Project Scope is invalid"};
    if(choice->missing)return {State::Missing,"Texture is missing; its UUID is retained"};
    if(!choice->runtime_artifact)return {State::Failed,"Source image has no runtime Texture Artifact; import is required"};
    if(!query)return {State::Loading,{}};
    if(query->error.type==preview::AssetPreviewErrorType::AssetMissing||query->error.type==preview::AssetPreviewErrorType::ArtifactMissing)
        return {State::Missing,query->error.user_message};
    if(query->error.failed() || query->state==preview::AssetPreviewState::Failed)
        return {State::Failed,query->error.user_message};
    if(query->showing_stale_preview || query->state==preview::AssetPreviewState::Stale || query->state==preview::AssetPreviewState::Cancelled)
        return {State::Loading,"Texture metadata is being refreshed"};
    const auto metadata=std::dynamic_pointer_cast<const preview::TexturePreviewMetadata>(query->metadata_payload);
    if(!metadata)return {State::Loading,{}};
    if(metadata->source_fallback || (metadata->source_format!=assets::PixelFormat::Rgba8Srgb &&
        metadata->source_format!=assets::PixelFormat::Rgba8Unorm))return {State::Failed,"Unsupported runtime Texture format"};
    const bool color=assets::material_texture_is_color(semantic);
    if((metadata->color_space==assets::ColorSpace::Srgb)!=color ||
        !assets::rgba8_texture_matches_sampling(metadata->source_format,
            color?assets::ColorSpace::Srgb:assets::ColorSpace::Linear))
        return {State::Failed,color?"This slot requires an sRGB color Texture":"This slot requires a Linear data Texture"};
    if(query->state!=preview::AssetPreviewState::Ready)return {State::Loading,{}};
    return {State::Ready,{}};
}
std::optional<std::string> material_texture_drop(const void* data,size_t size,uint32_t source_id,
    const MaterialTextureDrag* drag,const std::string& project,uint64_t token) {
    if(!drag || !data || size<2 || drag->project_uuid!=project || drag->project_token!=token || drag->source_id!=source_id)return {};
    const auto text=static_cast<const char*>(data);
    if(text[size-1]!=0 || std::memchr(text,0,size-1) || drag->path!=text)return {};
    return drag->uuid.empty()?std::nullopt:std::optional{drag->uuid};
}
}
