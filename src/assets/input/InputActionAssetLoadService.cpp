#include "InputActionAssetLoadService.h"

namespace sentwin::assets {

InputActionAssetLoadService::InputActionAssetLoadService(
    sentwin::core::ProjectContext project)
    : project_(std::move(project)) {}

std::optional<InputActionAssetLoadRequest>
InputActionAssetLoadService::begin_load(
    std::string_view asset_uuid,
    const AssetRegistry& registry,
    InputActionAssetResult* error) {
    const auto* entry = registry.find_by_uuid(std::string(asset_uuid));
    if (!entry || entry->type != AssetType::InputAction) {
        if (error) *error = InputActionAssetResult::failed(
            InputActionAssetError::RegistryMissing,
            "Input Action Asset is not registered in the current Project");
        return std::nullopt;
    }
    std::scoped_lock lock(mutex_);
    auto& generation = generations_[entry->handle.uuid];
    ++generation;
    if (generation == 0) ++generation;
    if (error) *error = InputActionAssetResult::ok();
    return InputActionAssetLoadRequest{
        project_.project_uuid, entry->handle.uuid, entry->relative_path,
        generation, project_generation_};
}

InputActionAssetLoadResult InputActionAssetLoadService::load(
    const InputActionAssetLoadRequest& request) const {
    InputActionAssetLoadResult result;
    result.request = request;
    {
        std::scoped_lock lock(mutex_);
        if (!current_locked(request)) {
            result.status = InputActionAssetResult::failed(
                InputActionAssetError::AsyncResultExpired,
                "Input Action Asset load request expired before parsing");
            return result;
        }
    }
    sentwin::input::InputActionAsset candidate;
    result.status = InputActionAssetSerializer::load(
        project_, project_.assets_root / request.relative_path, candidate);
    if (!result.status.success()) return result;
    if (candidate.uuid != request.asset_uuid) {
        result.status = InputActionAssetResult::failed(
            InputActionAssetError::InvalidDocument,
            "Input Action Asset UUID does not match the Registry identity");
        return result;
    }
    result.asset = std::move(candidate);
    return result;
}

InputActionAssetResult InputActionAssetLoadService::publish(
    InputActionAssetLoadResult result,
    sentwin::input::InputActionRuntime& runtime) {
    std::scoped_lock lock(mutex_);
    if (!current_locked(result.request))
        return InputActionAssetResult::failed(
            InputActionAssetError::AsyncResultExpired,
            "Stale Input Action Asset result was rejected");
    if (!result.status.success() || !result.asset) return result.status;
    std::string diagnostic;
    if (!runtime.set_asset(std::move(*result.asset), {}, &diagnostic))
        return InputActionAssetResult::failed(
            InputActionAssetError::ValidationFailed,
            "Input Action Runtime rejected the loaded asset", diagnostic);
    return InputActionAssetResult::ok();
}

void InputActionAssetLoadService::invalidate_asset(
    std::string_view asset_uuid) noexcept {
    std::scoped_lock lock(mutex_);
    auto& generation = generations_[std::string(asset_uuid)];
    ++generation;
    if (generation == 0) ++generation;
}

void InputActionAssetLoadService::invalidate_project() noexcept {
    std::scoped_lock lock(mutex_);
    ++project_generation_;
    if (project_generation_ == 0) ++project_generation_;
    generations_.clear();
}

std::uint64_t InputActionAssetLoadService::current_generation(
    std::string_view asset_uuid) const noexcept {
    std::scoped_lock lock(mutex_);
    const auto found = generations_.find(std::string(asset_uuid));
    return found == generations_.end() ? 0 : found->second;
}

bool InputActionAssetLoadService::current_locked(
    const InputActionAssetLoadRequest& request) const noexcept {
    if (request.project_uuid != project_.project_uuid ||
        request.project_generation != project_generation_) return false;
    const auto found = generations_.find(request.asset_uuid);
    return found != generations_.end() &&
        found->second == request.request_generation;
}

} // namespace sentwin::assets
