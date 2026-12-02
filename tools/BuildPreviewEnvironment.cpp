#include "assets/environment/EnvironmentAsset.h"
#include "assets/environment/PreviewEnvironmentProfile.h"
#include "assets/artifact/ModelArtifact.h"
#include <iostream>
#ifdef _WIN32
int wmain(int argc,wchar_t** argv) try {
#else
int main(int argc,char** argv) try {
#endif
    if(argc!=2)return 2;using namespace sentwin::assets;
    EnvironmentAsset a;a.handle.uuid="environment:preview-constant-v1";a.name="Fixed Preview Environment";
    a.source_uuid="builtin-preview-constant-v1";a.source_path="builtin/preview.hdr";a.source_hash="0000000000000001";
    a.settings={8,4,32,512};a.radiance.uuid=preview_environment_texture_uuid("radiance");a.diffuse.uuid=preview_environment_texture_uuid("diffuse");
    a.specular.uuid=preview_environment_texture_uuid("specular");a.brdf_lut.uuid=preview_environment_texture_uuid("lut");
    LinearPanorama p;p.width=4;p.height=2;p.pixels.assign(8,glm::vec3(.18f));
    EnvironmentPrepared prepared;std::string error;
    if(!precompute_environment(p,a,true,prepared,&error))throw std::runtime_error(error);
    const std::filesystem::path root(argv[1]);const char* names[]{"radiance.texture","diffuse.texture","specular.texture","brdf.texture"};
    for(size_t i=0;i<4;++i)if(!ModelArtifactWriter::write(prepared.textures[i],root/names[i],&error))throw std::runtime_error(error);
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
