#include "assets/environment/EnvironmentImportJob.h"
#include "assets/registry/AssetRegistryScanner.h"
#include "assets/AssetUuid.h"
#include "core/Utf8Path.h"
#include <glm/gtc/packing.hpp>
#include <chrono>
#include <fstream>
#include <iostream>
#include <thread>
#include <algorithm>
#include <array>
#include <cstring>
#define NOMINMAX
#include <windows.h>
#include <psapi.h>

// Explicit isolated diagnostic, not run during Editor startup or normal CTest.
// One fresh process per sample; OS counters include this executable/DLLs and
// publication, NOT just the precompute vectors or GPU allocations.
int wmain(int argc,wchar_t** argv) try {
    using namespace sentwin;using namespace assets;
    if(argc!=3)throw std::runtime_error("Usage: SenTwinEnvironmentMeasurements <new-absolute-directory> <512|4096>");
    const std::filesystem::path root(argv[1]);const auto width=std::stoul(argv[2]);
    if(!root.is_absolute()||std::filesystem::exists(root)||(width!=512&&width!=4096))throw std::runtime_error("An unused absolute fixture directory and width 512 or 4096 are required");
    const auto memory=[] {PROCESS_MEMORY_COUNTERS_EX value{};value.cb=sizeof(value);
        if(!GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&value),sizeof(value)))throw std::runtime_error("Process memory query failed");return value;};
    const auto baseline=memory();
    EnvironmentImportRequest request;request.project=core::ProjectContext::legacy_development(root,"Environment Measurement",generate_asset_uuid());
    request.operation_token=request.generation=1;std::string error;if(!request.project.ensure_writable_directories(&error))throw std::runtime_error(error);
    const auto source=request.project.assets_root/"measurement.hdr";
    {std::ofstream out(source,std::ios::binary);out<<"#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y "<<width/2<<" +X "<<width<<"\n";
        for(unsigned y=0;y<width/2;++y){const unsigned char header[]{2,2,static_cast<unsigned char>(width>>8),static_cast<unsigned char>(width&255)};out.write(reinterpret_cast<const char*>(header),4);
            const std::array<unsigned char,4> value=y<width/4?std::array<unsigned char,4>{128,64,32,131}:std::array<unsigned char,4>{32,64,128,130};
            for(auto channel:value)for(unsigned x=0;x<width;){const auto count=std::min(127u,unsigned(width)-x);const unsigned char run[]{static_cast<unsigned char>(128+count),channel};out.write(reinterpret_cast<const char*>(run),2);x+=count;}}
        if(!out)throw std::runtime_error("Measurement source write failed");}
    if(!read_texture_source_entry(source,request.project.assets_root,request.source,&error))throw std::runtime_error(error);
    const auto start=std::chrono::steady_clock::now();EnvironmentImportJob job;if(!job.start(request,&error))throw std::runtime_error(error);
    const auto deadline=start+std::chrono::minutes(3);
    while(!job.ready()){if(std::chrono::steady_clock::now()>deadline){job.cancel();throw std::runtime_error("Measurement timeout");}std::this_thread::sleep_for(std::chrono::milliseconds(1));}
    const auto result=job.take();if(!result||!result->success)throw std::runtime_error(result?result->error:"No environment result");
    const auto prepared=std::chrono::steady_clock::now();uint64_t bytes=0;float maximum=0;
    for(const auto& texture:result->prepared.textures){bytes+=texture.data.size();for(size_t i=0;i<texture.data.size();i+=2){uint16_t half;std::memcpy(&half,texture.data.data()+i,2);maximum=std::max(maximum,glm::unpackHalf1x16(half));}}
    if(maximum<=1)throw std::runtime_error("HDR dynamic range was lost");
    const auto before_publish=memory();PersistentArtifactRegistry registry;
    const auto publish_start=std::chrono::steady_clock::now();
    if(!job.publish(*result,request.project,1,1,registry,&error))throw std::runtime_error(error);
    const auto end=std::chrono::steady_clock::now();const auto peak=memory();
    std::cout<<"ENV_MEASURE,source_width="<<width<<",source_height="<<width/2<<",source_file_bytes="<<std::filesystem::file_size(source)
        <<",decoded_float_bytes="<<width*(width/2)*sizeof(glm::vec3)<<",cube=128,diffuse=16,lut=64,samples=128,prepared_bytes="<<bytes<<",max_half="<<maximum
        <<",prepare_ms="<<std::chrono::duration<double,std::milli>(prepared-start).count()<<",publish_ms="<<std::chrono::duration<double,std::milli>(end-publish_start).count()
        <<",baseline_working_set="<<baseline.WorkingSetSize<<",baseline_private_commit="<<baseline.PrivateUsage
        <<",prepare_peak_working_set="<<before_publish.PeakWorkingSetSize<<",process_peak_working_set="<<peak.PeakWorkingSetSize
        <<",process_peak_commit="<<peak.PeakPagefileUsage<<'\n';
    std::cout<<"ENV_SCOPE,fresh process; source written just before prepare (OS file cache warm); CPU import/publish only; process peaks include DLL/runtime overhead; output="<<core::path_to_utf8(root)<<'\n';
    return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
