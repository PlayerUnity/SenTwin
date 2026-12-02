#pragma once
#include "../assets/environment/EnvironmentImportJob.h"
#include <optional>

class AssetManager;
namespace sentwin::editor {
// One explicit Project operation, never a per-frame retry or second Registry.
class EnvironmentImportCoordinator {
public:
    enum class State { Idle, Queued, Preparing, Publishing, Ready, Failed, Cancelled };
    void request(assets::AssetRegistryEntry source,assets::EnvironmentSettings settings={}) {if(!busy()){queued_=std::move(source);settings_=settings;state_=State::Queued;error_.clear();}}
    void retry(){if(state_==State::Failed&&source_)request(*source_,settings_);}
    void cancel(){++generation_;queued_.reset();result_.reset();if(job_)job_->cancel();state_=State::Cancelled;}
    void reset(){cancel();job_.reset();source_.reset();project_.clear();environment_uuid_.clear();error_.clear();state_=State::Idle;}
    void pump(AssetManager&,uint64_t operation_token);
    bool busy() const{return state_==State::Queued||state_==State::Preparing||state_==State::Publishing;}
    State state() const{return state_;}
    const std::string& error() const{return error_;}
    const std::string& environment_uuid() const{return environment_uuid_;}
    uint64_t attempts() const{return generation_;}
private:
    State state_=State::Idle;std::string project_,error_,environment_uuid_;uint64_t generation_=0,operation_=0;
    std::optional<assets::AssetRegistryEntry> queued_,source_;
    std::unique_ptr<assets::EnvironmentImportJob> job_;
    std::shared_ptr<const assets::EnvironmentImportResult> result_;
    assets::EnvironmentSettings settings_;
};
}
