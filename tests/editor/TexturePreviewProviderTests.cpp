#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#include "editor/preview/TexturePreviewProvider.h"
#include "editor/preview/AssetPreviewService.h"
#include <iostream>
#include <stdexcept>
#include <fstream>
#include <chrono>
#include <future>
#include <atomic>
#include <thread>
using namespace sentwin::editor::preview;
using namespace sentwin::assets;
void check(bool value) { if(!value) throw std::runtime_error("Texture preview assertion failed"); }
int main() {
    check(fit_texture_preview_thumbnail(128,64,16)==std::pair{16.f,8.f});
    check(fit_texture_preview_thumbnail(64,128,16)==std::pair{8.f,16.f});
    check(fit_texture_preview_thumbnail(0,128,16)==std::pair{0.f,0.f});
    AssetPreviewRequest r; r.key.project_uuid="project"; r.key.asset_uuid="texture";
    r.key.preview_type=AssetPreviewType::Texture; r.key.width=2; r.key.height=2; r.request_generation=7;
    TextureAsset t; t.handle.uuid="texture"; t.width=4;t.height=4;t.mip_count=2;
    t.format=PixelFormat::Rgba8Srgb;t.color_space=ColorSpace::Srgb;
    t.data.resize(80,std::byte{128});t.mip_levels={{4,4,1,0,0,0,64},{2,2,1,0,1,64,16}};
    auto out=TexturePreviewProvider::prepare_artifact_pixels(r,t);
    check(out.ready_for_gpu() && out.width==2 && out.rgba8_pixels.size()==16 && out.request_generation==7);
    auto meta=std::dynamic_pointer_cast<const TexturePreviewMetadata>(out.render_payload);
    check(meta && meta->selected_mip==1 && meta->color_space==ColorSpace::Srgb);
    t.usage=TextureUsage::Normal;out=TexturePreviewProvider::prepare_artifact_pixels(r,t);
    check(std::dynamic_pointer_cast<const TexturePreviewMetadata>(out.render_payload)->color_space==ColorSpace::Linear);
    t.mip_levels[1].byte_offset=100;
    check(!TexturePreviewProvider::prepare_artifact_pixels(r,t).ready_for_gpu());
    TexturePreviewProvider missing("project",{{"texture",{{},"not-existing.png"}}},{});
    check(missing.prepare_cpu(r).error.type==AssetPreviewErrorType::AssetMissing);
    r.key.project_uuid="other";
    check(missing.prepare_cpu(r).error.type==AssetPreviewErrorType::GenerationExpired);
    r.key.project_uuid="project";
    const auto dir=std::filesystem::temp_directory_path()/
        ("sentwin-texture-preview-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(dir);
    const auto source=dir/"sample.bmp";
    unsigned char bmp[58]={};
    bmp[0]=66;bmp[1]=77;bmp[2]=58;bmp[10]=54;bmp[14]=40;
    bmp[18]=1;bmp[22]=1;bmp[26]=1;bmp[28]=24;bmp[34]=4;bmp[56]=255;
    {std::ofstream f(source,std::ios::binary);f.write(reinterpret_cast<const char*>(bmp),sizeof(bmp));}
    TexturePreviewProvider real("project",{{"texture",{{},source}}},{});
    out=real.prepare_cpu(r);
    check(out.ready_for_gpu() && out.width==1 && out.rgba8_pixels[0]==std::byte{255});
    check(std::dynamic_pointer_cast<const TexturePreviewMetadata>(out.render_payload)->source_fallback);
    TexturePreviewProvider fallback("project",{{"texture",{"missing.ntexture",source}}},
        [](const auto&,auto&,auto* error) {if(error)*error="Artifact unavailable";return false;});
    check(fallback.prepare_cpu(r).ready_for_gpu());
    {std::ofstream f(source,std::ios::binary|std::ios::trunc);f<<"corrupt";}
    check(real.prepare_cpu(r).error.type==AssetPreviewErrorType::DecodeFailed);
    const auto hdr=dir/"sample.hdr";
    {std::ofstream f(hdr,std::ios::binary);f<<"#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 1 +X 1\n";
        const unsigned char pixel[4]={128,128,128,130};f.write(reinterpret_cast<const char*>(pixel),4);}
    TexturePreviewProvider hdr_provider("project",{{"texture",{{},hdr}}},{});
    out=hdr_provider.prepare_cpu(r);
    check(out.ready_for_gpu() && std::dynamic_pointer_cast<const TexturePreviewMetadata>(out.render_payload)->hdr_tone_mapped);
    check(std::to_integer<int>(out.rgba8_pixels[0])>128 && std::to_integer<int>(out.rgba8_pixels[0])<255);
    t.mip_levels[1].byte_offset=64;
    TexturePreviewProvider artifact("project",{{"texture",{"fake.ntexture",source}}},
        [t](const auto&,auto& output,auto*) {output=t;return true;});
    check(artifact.prepare_cpu(r).ready_for_gpu());
    auto registry=std::make_shared<AssetPreviewRegistry>();
    auto started=std::make_shared<std::promise<void>>();
    auto future=started->get_future();
    auto release=std::make_shared<std::promise<void>>();
    auto gate=release->get_future().share();
    registry->register_provider(AssetType::Texture,
        std::make_shared<TexturePreviewProvider>("project",
            std::map<std::string,TexturePreviewLocation>{{"texture",{"fake.ntexture",source}}},
            [t,started,gate](const auto&,auto& output,auto*) {
                started->set_value();gate.wait();output=t;return true;
            }));
    AssetPreviewService service(registry);service.activate_project("project",1);
    r.asset_type=AssetType::Texture;r.project_lifecycle_operation_token=1;
    check(service.query_or_schedule(r).state==AssetPreviewState::Queued);
    check(future.wait_for(std::chrono::seconds(2))==std::future_status::ready);
    service.invalidate_asset("project","texture",AssetPreviewInvalidationReason::Reimported);
    release->set_value();
    check(service.wait_for_idle(std::chrono::seconds(2)));
    service.pump_cpu_completions();
    check(service.take_ready_for_gpu(8).empty() && service.stats().stale_results>=1);
    service.begin_project_close("project");
    check(service.query_or_schedule(r).state==AssetPreviewState::Cancelled);
    service.shutdown();
    std::filesystem::remove_all(dir);
    std::cout<<"Texture CPU preview tests passed\n";
}
