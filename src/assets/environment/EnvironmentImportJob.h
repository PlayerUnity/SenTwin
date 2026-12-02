#pragma once
#include "EnvironmentAsset.h"
#include "../AssetLoadJob.h"
#include "../artifact/PersistentArtifactRegistry.h"

namespace sentwin::assets {
struct EnvironmentImportRequest {
    core::ProjectContext project;
    AssetRegistryEntry source; // existing Texture source UUID/.meta, AssetsRoot-relative
    EnvironmentSettings settings;
    uint64_t operation_token = 0, generation = 0;
};
struct EnvironmentImportResult {
    EnvironmentImportRequest request;
    EnvironmentPrepared prepared;
    bool success = false, cache_hit = false, shared_lut_hit = false;
    uint64_t clamped_channels = 0;
    std::string error;
};
// Uses the existing AssetLoadTicket/std::async cancel/drain protocol. Own one
// job per Project import operation, not one job per UI query or per frame.
class EnvironmentImportJob {
public:
    ~EnvironmentImportJob();
    bool start(EnvironmentImportRequest, std::string* error = nullptr);
    void cancel();
    bool ready() const;
    std::shared_ptr<const EnvironmentImportResult> take();
    std::shared_ptr<AssetLoadTicket> ticket() const { return ticket_; }
    // Explicit non-draw import boundary. Rechecks Project token/generation,
    // source identity/hash; never publishes an old worker result.
    bool publish(const EnvironmentImportResult&, const core::ProjectContext& current_project,
        uint64_t operation_token, uint64_t generation, PersistentArtifactRegistry&,
        std::string* error = nullptr);
private:
    std::shared_ptr<AssetLoadTicket> ticket_;
    std::future<std::shared_ptr<const EnvironmentImportResult>> future_;
};
std::filesystem::path environment_artifact_path(const EnvironmentAsset&);
std::filesystem::path environment_texture_path(const AssetHandle&);
} // namespace sentwin::assets
