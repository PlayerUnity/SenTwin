#include "AssetPreviewRegistry.h"

#include <functional>
#include <utility>

namespace sentwin::editor::preview {
namespace {

class DefaultAssetPreviewProvider final : public IAssetPreviewProvider {
public:
    AssetPreviewType preview_type() const noexcept override {
        return AssetPreviewType::Default;
    }
    std::string_view provider_name() const noexcept override {
        return "Default Asset Preview";
    }
    AssetPreviewCpuResult prepare_cpu(
        const AssetPreviewRequest& request) override {
        AssetPreviewCpuResult result;
        result.key = request.key;
        result.request_generation = request.request_generation;
        result.state = AssetPreviewState::ReadyForGpu;
        result.width = request.key.width;
        result.height = request.key.height;
        return result;
    }
};

template <typename T>
void hash_combine(std::size_t& seed, const T& value) noexcept {
    const std::size_t hash = std::hash<T>{}(value);
    seed ^= hash + 0x9e3779b97f4a7c15ull + (seed << 6) + (seed >> 2);
}

} // namespace

std::size_t AssetPreviewKeyHash::operator()(
    const AssetPreviewKey& key) const noexcept {
    std::size_t result = 0;
    hash_combine(result, key.project_uuid);
    hash_combine(result, key.asset_uuid);
    hash_combine(result, key.artifact_generation);
    hash_combine(result, static_cast<std::uint8_t>(key.preview_type));
    hash_combine(result, key.width);
    hash_combine(result, key.height);
    hash_combine(result, key.preview_settings_generation);
    hash_combine(result, key.dependency_generation);
    hash_combine(result, key.content_generation);
    return result;
}

bool asset_preview_result_expired(
    const AssetPreviewRequest& current,
    const AssetPreviewCpuResult& result) noexcept {
    return !current.valid() || result.key != current.key ||
        result.request_generation != current.request_generation;
}

const char* asset_preview_type_name(AssetPreviewType type) noexcept {
    switch (type) {
    case AssetPreviewType::Default: return "Default";
    case AssetPreviewType::Texture: return "Texture";
    case AssetPreviewType::Material: return "Material";
    case AssetPreviewType::Mesh: return "Mesh";
    case AssetPreviewType::Model: return "Model";
    }
    return "Default";
}

const char* asset_preview_state_name(AssetPreviewState state) noexcept {
    switch (state) {
    case AssetPreviewState::NotRequested: return "NotRequested";
    case AssetPreviewState::Queued: return "Queued";
    case AssetPreviewState::Preparing: return "Preparing";
    case AssetPreviewState::ReadyForGpu: return "ReadyForGpu";
    case AssetPreviewState::Rendering: return "Rendering";
    case AssetPreviewState::Ready: return "Ready";
    case AssetPreviewState::Failed: return "Failed";
    case AssetPreviewState::Cancelled: return "Cancelled";
    case AssetPreviewState::Stale: return "Stale";
    case AssetPreviewState::Waiting: return "Waiting";
    }
    return "NotRequested";
}

AssetPreviewError classify_preview_error(AssetPreviewError error) {
    if(error.recovery!=AssetPreviewRecovery::None)return error;
    switch(error.type) {
    case AssetPreviewErrorType::None: break;
    case AssetPreviewErrorType::AssetMissing:case AssetPreviewErrorType::ArtifactMissing:
    case AssetPreviewErrorType::GenerationExpired:error.recovery=AssetPreviewRecovery::ResourceChangeOrRetry;break;
    case AssetPreviewErrorType::BudgetExceeded:error.recovery=AssetPreviewRecovery::BudgetConfigurationOrRetry;break;
    case AssetPreviewErrorType::CapacityUnavailable:error.recovery=AssetPreviewRecovery::CapacityThenRetry;break;
    case AssetPreviewErrorType::AdmissionSuppressed:error.recovery=AssetPreviewRecovery::CooldownOrRetry;break;
    case AssetPreviewErrorType::Cancelled:error.recovery=AssetPreviewRecovery::Lifecycle;break;
    default:error.recovery=AssetPreviewRecovery::ExplicitRetry;break;
    }
    return error;
}
bool preview_request_retryable(const AssetPreviewQueryResult& query) noexcept {
    if(query.error.type==AssetPreviewErrorType::GenerationExpired || query.error.recovery==AssetPreviewRecovery::ExistingGpuRequest)return false;
    return query.state==AssetPreviewState::Failed || query.state==AssetPreviewState::Waiting ||
        query.state==AssetPreviewState::Cancelled || query.state==AssetPreviewState::Stale;
}

AssetPreviewRegistry::AssetPreviewRegistry(
    std::shared_ptr<IAssetPreviewProvider> default_provider)
    : default_provider_(default_provider ? std::move(default_provider) :
          std::make_shared<DefaultAssetPreviewProvider>()) {}

AssetPreviewRegistrationResult AssetPreviewRegistry::register_provider(
    assets::AssetType asset_type,
    std::shared_ptr<IAssetPreviewProvider> provider,
    bool replace) {
    if (asset_type == assets::AssetType::Unknown || !provider)
        return AssetPreviewRegistrationResult::InvalidProvider;
    const auto found = providers_.find(asset_type);
    if (found != providers_.end() && !replace)
        return AssetPreviewRegistrationResult::InvalidProvider;
    const bool replaced = found != providers_.end();
    providers_[asset_type] = std::move(provider);
    return replaced ? AssetPreviewRegistrationResult::Replaced :
        AssetPreviewRegistrationResult::Registered;
}

std::shared_ptr<IAssetPreviewProvider> AssetPreviewRegistry::provider_for(
    assets::AssetType asset_type) const noexcept {
    const auto found = providers_.find(asset_type);
    return found == providers_.end() ? default_provider_ : found->second;
}

} // namespace sentwin::editor::preview
