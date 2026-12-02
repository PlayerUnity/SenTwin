#pragma once
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <string_view>

namespace sentwin::assets::diagnostics {
enum class Phase : size_t { Scan, Diff, Load, Repair, Save, Summary, Count };
enum class Work : size_t { ArtifactFilesVisited, SourceFilesVisited, IdentityRequests,
    FileOpenAttempts, SourceMetaReads, DependencyDecodes, FilesystemProbes, SnapshotCacheHits,
    FileWriteOpenAttempts, ArtifactReadCalls, ArtifactReadBytes, Count };
inline constexpr std::array<const char*,size_t(Phase::Count)> phase_names{
    "ArtifactScan","RegistryDiff","PersistentLoad","Repair","Save","Summary"};
struct PhaseReport { double milliseconds=0; std::array<uint64_t,size_t(Work::Count)> work{}; };
struct Report { bool enabled=false; double total_ms=0; std::array<PhaseReport,size_t(Phase::Count)> phases{}; };
// Stack-borrowed telemetry only; not a second asset/cache authority. Background
// workers are excluded from these synchronous startup/refresh application counts.
struct Active { Report* report;Phase phase=Phase::Scan; };
inline thread_local Active* active=nullptr;
inline void count(Work work,uint64_t amount=1) {
    if(active)active->report->phases[size_t(active->phase)].work[size_t(work)]+=amount;
}
inline bool requested() {
    const auto enabled=[](const char* key){const auto* value=std::getenv(key);return value && std::string_view(value)=="1";};
    return enabled("SENTWIN_REGISTRY_DIAGNOSTICS") || enabled("SENTWIN_FRAME_DIAGNOSTICS");
}
class Session {
    using Clock=std::chrono::steady_clock;
    Report report_;
    Active local_{&report_},*previous_=nullptr;
    Clock::time_point started_{},phase_started_{};
    bool finished_=false;
public:
    explicit Session(bool enabled=requested()) {
        report_.enabled=enabled;
        if(enabled){previous_=active;active=&local_;started_=phase_started_=Clock::now();}
    }
    Session(const Session&)=delete;
    Session& operator=(const Session&)=delete;
    void phase(Phase value) {
        if(!report_.enabled || finished_)return;
        const auto now=Clock::now();
        report_.phases[size_t(local_.phase)].milliseconds+=std::chrono::duration<double,std::milli>(now-phase_started_).count();
        local_.phase=value;phase_started_=now;
    }
    const Report& finish() {
        if(report_.enabled && !finished_){phase(local_.phase);report_.total_ms=std::chrono::duration<double,std::milli>(Clock::now()-started_).count();active=previous_;}
        finished_=true;return report_;
    }
    ~Session(){finish();}
};
}
