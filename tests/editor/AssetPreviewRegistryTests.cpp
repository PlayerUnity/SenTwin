#include "editor/preview/AssetPreviewRegistry.h"

#include <cassert>
#include <memory>
#include <string_view>
#include <unordered_set>

namespace {

using namespace sentwin::editor::preview;

class TestProvider final : public IAssetPreviewProvider {
public:
    explicit TestProvider(AssetPreviewType type) : type_(type) {}

    AssetPreviewType preview_type() const noexcept override { return type_; }
    std::string_view provider_name() const noexcept override {
        return "Test Preview";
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

private:
    AssetPreviewType type_;
};

AssetPreviewRequest make_request(std::string project = "project-a") {
    AssetPreviewRequest request;
    request.key.project_uuid = std::move(project);
    request.key.asset_uuid = "asset-1";
    request.key.artifact_generation = 7;
    request.key.preview_type = AssetPreviewType::Texture;
    request.key.width = 128;
    request.key.height = 96;
    request.key.preview_settings_generation = 3;
    request.asset_type = sentwin::assets::AssetType::Texture;
    request.request_generation = 11;
    request.resolved_input_path = "assets/textures/example.png";
    return request;
}

void test_registration_and_type_matching() {
    AssetPreviewRegistry registry;
    auto texture = std::make_shared<TestProvider>(AssetPreviewType::Texture);
    assert(registry.register_provider(sentwin::assets::AssetType::Texture,
               texture) == AssetPreviewRegistrationResult::Registered);
    assert(registry.provider_for(sentwin::assets::AssetType::Texture) == texture);
    assert(registry.provider_for(sentwin::assets::AssetType::Texture)
               ->preview_type() == AssetPreviewType::Texture);
    assert(registry.registered_count() == 1);

    auto replacement =
        std::make_shared<TestProvider>(AssetPreviewType::Texture);
    assert(registry.register_provider(sentwin::assets::AssetType::Texture,
               replacement) == AssetPreviewRegistrationResult::InvalidProvider);
    assert(registry.register_provider(sentwin::assets::AssetType::Texture,
               replacement, true) == AssetPreviewRegistrationResult::Replaced);
    assert(registry.provider_for(sentwin::assets::AssetType::Texture) ==
        replacement);
    assert(registry.register_provider(sentwin::assets::AssetType::Unknown,
               replacement) == AssetPreviewRegistrationResult::InvalidProvider);
}

void test_unknown_type_uses_default_provider() {
    AssetPreviewRegistry registry;
    auto fallback = registry.default_provider();
    assert(fallback);
    assert(fallback->preview_type() == AssetPreviewType::Default);
    assert(registry.provider_for(sentwin::assets::AssetType::Animation) ==
        fallback);
    assert(registry.provider_for(sentwin::assets::AssetType::Unknown) == fallback);
}

void test_cache_key_identity_and_project_isolation() {
    const auto first = make_request().key;
    auto same = first;
    same.project_uuid = first.project_uuid;
    assert(first == same);
    assert(AssetPreviewKeyHash{}(first) == AssetPreviewKeyHash{}(same));

    auto other_project = first;
    other_project.project_uuid = "project-b";
    assert(first != other_project);

    std::unordered_set<AssetPreviewKey, AssetPreviewKeyHash> keys;
    keys.insert(first);
    keys.insert(same);
    keys.insert(other_project);
    assert(keys.size() == 2);
}

void test_generation_expiration() {
    const auto request = make_request();
    TestProvider provider(AssetPreviewType::Texture);
    const auto current = provider.prepare_cpu(request);
    assert(!asset_preview_result_expired(request, current));

    auto newer_request = request;
    ++newer_request.request_generation;
    assert(asset_preview_result_expired(newer_request, current));

    auto newer_artifact = request;
    ++newer_artifact.key.artifact_generation;
    assert(asset_preview_result_expired(newer_artifact, current));

    auto other_project = request;
    other_project.key.project_uuid = "project-b";
    assert(asset_preview_result_expired(other_project, current));
}

void test_structured_error_identity() {
    AssetPreviewError error;
    error.type = AssetPreviewErrorType::ArtifactMissing;
    error.user_message = "Preview source is unavailable.";
    error.asset_uuid = "asset-1";
    error.trace_detail = "artifact generation 7 was not found";
    assert(error.failed());
    assert(error.asset_uuid == "asset-1");
    assert(!error.user_message.empty());
    assert(!error.trace_detail.empty());
}

} // namespace

int main() {
    test_registration_and_type_matching();
    test_unknown_type_uses_default_provider();
    test_cache_key_identity_and_project_isolation();
    test_generation_expiration();
    test_structured_error_identity();
    return 0;
}
