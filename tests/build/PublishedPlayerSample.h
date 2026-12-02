#pragma once
#include "build/PlayerBuildService.h"
#include "assets/registry/AssetRegistryScanner.h"
#include "core/ProjectDescriptor.h"
#include "core/BuildSettingsService.h"
#include "core/Log.h"
#include "player/PlayerSceneSession.h"
#include "scene/UIInputFieldComponent.h"
#include "scene/UITextComponent.h"
#include "scene/Scene.h"
#include "input/InputDeviceState.h"
#include "runtime/ui/SceneUILayoutSnapshot.h"
#include "runtime/ui/UIRuntimeLayoutSystem.h"
#include <nlohmann/json.hpp>
#include <fstream>
#include <thread>
#include <iostream>
#include <set>
#include <cstdio>
#include <chrono>
#include <functional>
namespace sentwin::test {
inline void publish_scripted_player_sample(const std::filesystem::path& workspace,
    const std::filesystem::path& project_file,const std::filesystem::path& output,
    const std::function<void(build::PlayerBuildRequest&)>& prepare_sample = {}) {
    namespace fs=std::filesystem;using namespace sentwin;using Json=nlohmann::json;
    const auto require=[](bool ok,const std::string& why){if(!ok)throw std::runtime_error(why);};
        core::ProjectDescriptor descriptor;std::string error;
        require(core::ProjectDescriptorSerializer::load(project_file,descriptor,&error),error);
        build::PlayerBuildRequest request;request.build_generation=1;
        auto& data=request.data;auto& dep=data.dependency_request;
        dep.project=core::ProjectContext::legacy_development(project_file.parent_path(),descriptor.project_name,descriptor.project_uuid);
        dep.project.project_file=project_file;
        auto scan=assets::scan_asset_registry(dep.project.assets_root,dep.project.project_uuid);require(!scan.has_issues(),scan.has_issues()?"Sample asset metadata scan failed: "+scan.issues.front().path.string()+": "+scan.issues.front().message:"");dep.asset_registry=std::move(scan.registry);
        auto settings=core::BuildSettingsService::load(dep.project,&dep.asset_registry);require(settings.result.success()&&settings.settings.has_value(),settings.result.message);dep.settings=*settings.settings;
        if(prepare_sample)prepare_sample(request);
        const auto assemblies=dep.project.library_root/"ScriptAssemblies";
        std::ifstream stream(assemblies/"ScriptManifest.json");Json manifest;stream>>manifest;
        const std::string assembly_id="script-assembly:"+dep.project.project_uuid;
        dep.published_script_assemblies[assembly_id]="ProjectScripts.dll";
        for(const auto& source:manifest.at("sources"))dep.script_assembly_dependencies[source.at("assetUuid").get<std::string>()]=assembly_id;
        data.project_generation=1;data.scripts={dep.project.project_uuid,1,manifest.at("generation").get<std::uint64_t>(),assemblies/"ProjectScripts.dll",assemblies/"ScriptManifest.json",{},true,false};
        data.output_directory=output;data.editor_installation_root=workspace/"build/sentwin/Debug";
        data.hub_installation_root=workspace/"build/sentwin/Hub/Debug";
        const auto player=workspace/"build/sentwin/Player/Debug";
        const auto core=workspace/"managed/SenTwin.ScriptCore/bin/Debug/net10.0";
        const auto host=workspace/"managed/SenTwin.ScriptHost/bin/Debug/net10.0";
        data.runtime_input_roots={player,core,host};
        std::set<fs::path> names;
        for(const auto& root:{player,data.editor_installation_root}) {
            request.player_file_roots.push_back(root);
            for(const auto& file:fs::directory_iterator(root))if(file.is_regular_file()&&
                (file.path().extension()==".dll"||file.path().filename()=="SenTwinPlayer.exe")&&names.insert(file.path().filename()).second)
                request.player_files.push_back({file.path(),file.path().filename()});
        }
        for(const auto& file:fs::recursive_directory_iterator(player/"Data"))if(file.is_regular_file())
            data.runtime_files.push_back({file.path(),file.path().lexically_relative(player/"Data")});
        data.runtime_files.push_back({core/"SenTwin.ScriptCore.dll","Managed/SenTwin.ScriptCore.dll"});
        for(const auto* name:{"SenTwin.ScriptHost.dll","SenTwin.ScriptHost.runtimeconfig.json"})data.runtime_files.push_back({host/name,fs::path("Managed")/name});
        const fs::path dotnet=SENTWIN_SAMPLE_DOTNET_ROOT;
        data.runtime_input_roots.push_back(dotnet);
        data.dotnet_runtime_version=SENTWIN_SAMPLE_DOTNET_VERSION;
        request.runtime_directories.push_back({dotnet/"host/fxr"/data.dotnet_runtime_version,fs::path("DotNet/host/fxr")/data.dotnet_runtime_version});
        request.runtime_directories.push_back({dotnet/"shared/Microsoft.NETCore.App"/data.dotnet_runtime_version,fs::path("DotNet/shared/Microsoft.NETCore.App")/data.dotnet_runtime_version});
        for(const auto* name:{"dotnet.exe","LICENSE.txt","ThirdPartyNotices.txt"})
            if(fs::is_regular_file(dotnet/name))data.runtime_files.push_back({dotnet/name,fs::path("DotNet")/name});
        build::PlayerBuildService service;require(service.start(request),"Package build did not start");
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::minutes(3);
        while(service.busy()&&std::chrono::steady_clock::now()<deadline)std::this_thread::sleep_for(std::chrono::milliseconds(10));
        require(!service.busy(),"Package build timed out");
        auto result=service.try_take_result(dep.project.project_uuid,1);require(result.has_value(),"No package result");
        require(result->success(),result->message+" path="+result->error_path.string());
}
}
