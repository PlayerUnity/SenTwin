#include "assets/environment/EnvironmentImportJob.h"
#include "assets/registry/AssetRegistryScanner.h"
#include "core/ProjectLoader.h"
#include "core/Utf8Path.h"
#include <iostream>
#include <thread>

static int run(int argc,const char* const* argv) try {
    if(argc!=3 && argc!=4) {
        std::cerr<<"Usage: SenTwinEnvironmentCompiler <project.project> <AssetsRoot-relative.hdr> [preview|standard]\n";return 2;
    }
    auto loaded=sentwin::core::ProjectLoader::load(sentwin::core::path_from_utf8(argv[1]));
    if(!loaded.success)throw std::runtime_error(loaded.message);
    using namespace sentwin::assets;
    EnvironmentImportRequest request;request.project=loaded.context;request.operation_token=1;request.generation=1;
    if(argc==4){const std::string profile=argv[3];if(profile=="preview")request.settings={32,8,32,64};
        else if(profile!="standard")throw std::runtime_error("Unknown profile: use preview or standard");}
    std::string error;
    if(!read_texture_source_entry(request.project.assets_root/sentwin::core::path_from_utf8(argv[2]),request.project.assets_root,request.source,&error))throw std::runtime_error(error);
    PersistentArtifactRegistry registry;
    if(std::filesystem::exists(request.project.artifact_registry_path())&&!registry.load(request.project.artifact_registry_path(),&error))throw std::runtime_error(error);
    EnvironmentImportJob job;if(!job.start(request,&error))throw std::runtime_error(error);
    while(!job.ready())std::this_thread::sleep_for(std::chrono::milliseconds(25));
    const auto result=job.take();if(!result->success)throw std::runtime_error(result->error);
    if(!job.publish(*result,request.project,1,1,registry,&error))throw std::runtime_error(error);
    std::cout<<"Environment UUID: "<<result->prepared.asset.handle.uuid<<"\nArtifact: "
        <<sentwin::core::path_to_utf8(environment_artifact_path(result->prepared.asset))<<"\nCache hit: "<<result->cache_hit
        <<"\nShared LUT hit: "<<result->shared_lut_hit<<"\nClamped HDR channels: "<<result->clamped_channels<<"\n";
    return 0;
} catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}

#ifdef _WIN32
int wmain(int argc,wchar_t** argv) {
    std::vector<std::string> utf8;std::vector<const char*> arguments;utf8.reserve(argc);arguments.reserve(argc);
    for(int i=0;i<argc;++i)utf8.push_back(sentwin::core::path_to_utf8(std::filesystem::path(argv[i])));
    for(const auto& value:utf8)arguments.push_back(value.c_str());
    return run(argc,arguments.data());
}
#else
int main(int argc,char** argv){return run(argc,argv);}
#endif
