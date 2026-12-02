#pragma once

#include "../../assets/registry/AssetRegistryEntry.h"
#include "PreviewBudget.h"

#include <cstddef>
#include <compare>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace sentwin::assets { struct MaterialAsset; }

namespace sentwin::editor::preview {

class IAssetPreviewCpuPayload {
public:
    virtual ~IAssetPreviewCpuPayload() = default;
    virtual std::size_t estimated_bytes() const noexcept = 0;
    virtual std::size_t gpu_upload_bytes() const noexcept { return 0; }
};

enum class AssetPreviewType : std::uint8_t {
    Default,
    Texture,
    Material,
    Mesh,
    Model,
};

enum class AssetPreviewState : std::uint8_t {
    NotRequested,
    Queued,
    Preparing,
    ReadyForGpu,
    Rendering,
    Ready,
    Failed,
    Cancelled,
    Stale,
    Waiting,
};

enum class AssetPreviewPriority : std::uint8_t {
    Inspector = 0,
    ProjectVisible = 1,
    RecentlyVisible = 2,
    WarmCache = 3,
};

// Service-local demand owners. Zero is a bounded one-shot/prefetch lease.
inline constexpr uint64_t project_preview_consumer = 1;
inline constexpr uint64_t inspector_preview_consumer = 2;
enum class AssetPreviewCancelReason : uint8_t { NoConsumers, Superseded, Invalidated, ProjectClose, Shutdown, Count };

enum class AssetPreviewErrorType : std::uint8_t {
    None,
    InvalidRequest,
    UnsupportedType,
    AssetMissing,
    ArtifactMissing,
    DecodeFailed,
    Cancelled,
    GenerationExpired,
    InternalError,
    BudgetExceeded,
    ResourcePending,
    CapacityUnavailable,
    TemporaryUnavailable,
    AdmissionSuppressed,
};

enum class AssetPreviewRecovery : uint8_t {
    None, ResourceChangeOrRetry, ExplicitRetry, BudgetConfigurationOrRetry,
    CapacityThenRetry, CooldownOrRetry, Lifecycle, ExistingGpuRequest,
};

struct AssetPreviewKey {
    std::string project_uuid;
    std::string asset_uuid;
    std::uint64_t artifact_generation = 0;
    AssetPreviewType preview_type = AssetPreviewType::Default;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint64_t preview_settings_generation = 0;
    // Combined generation of referenced assets (for example material
    // textures). Paths are deliberately not part of this identity.
    std::uint64_t dependency_generation = 0;
    std::uint64_t content_generation = 0; // monotonic Project material publication, including Cancel

    bool valid() const noexcept {
        return !project_uuid.empty() && !asset_uuid.empty() &&
            width > 0 && height > 0;
    }
    auto operator<=>(const AssetPreviewKey&) const = default;
};

struct AssetPreviewKeyHash {
    std::size_t operator()(const AssetPreviewKey& key) const noexcept;
};

struct ModelPreviewCameraSettings {
    bool enabled=false;
    float yaw_degrees=25.f,pitch_degrees=15.f,distance_scale=1.f;
    auto operator<=>(const ModelPreviewCameraSettings&)const=default;
};
struct AssetPreviewRequest {
    AssetPreviewKey key;
    assets::AssetType asset_type = assets::AssetType::Unknown;
    std::uint64_t request_generation = 0;
    std::uint64_t project_lifecycle_operation_token = 0;
    // Resolution data only. It is deliberately excluded from identity and
    // may be refreshed after an asset move without changing the cache key.
    std::filesystem::path resolved_input_path;
    AssetPreviewPriority priority = AssetPreviewPriority::WarmCache;
    uint64_t consumer_id = 0;
    bool realtime = false;
    ModelPreviewCameraSettings model_camera;
    // Owned CPU draft, only for the existing Material provider. No UI/Scene pointers.
    std::shared_ptr<const assets::MaterialAsset> material_override;
    std::vector<std::string> dependencies; // bounded referenced Texture UUID values, not a second registry
    PreviewPreparationLimits preparation_limits;
    std::shared_ptr<std::atomic<bool>> preparation_cancelled;

    bool valid() const noexcept {
        return key.valid() && request_generation > 0 && (!model_camera.enabled ||
            (std::isfinite(model_camera.yaw_degrees) && std::isfinite(model_camera.pitch_degrees) &&
             std::isfinite(model_camera.distance_scale) && model_camera.distance_scale>0));
    }
};

// Opaque publication identity. UI and providers cannot turn this into an
// ImGui or graphics-API object; a future renderer bridge owns that mapping.
struct AssetPreviewHandle {
    std::uint64_t id = 0;
    std::uint64_t generation = 0;

    bool valid() const noexcept { return id != 0 && generation != 0; }
    auto operator<=>(const AssetPreviewHandle&) const = default;
};

struct AssetPreviewError {
    AssetPreviewErrorType type = AssetPreviewErrorType::None;
    std::string user_message;
    std::string asset_uuid;
    std::string trace_detail;
    AssetPreviewRecovery recovery = AssetPreviewRecovery::None;

    bool failed() const noexcept {
        return type != AssetPreviewErrorType::None && type != AssetPreviewErrorType::ResourcePending &&
            type != AssetPreviewErrorType::CapacityUnavailable && type != AssetPreviewErrorType::AdmissionSuppressed;
    }
};

struct AssetPreviewCpuResult {
    AssetPreviewKey key;
    std::uint64_t request_generation = 0;
    AssetPreviewState state = AssetPreviewState::NotRequested;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    // Optional provider-produced RGBA8 pixels. Mesh/material/model providers
    // may leave this empty for a later renderer-owned preview description.
    std::vector<std::byte> rgba8_pixels;
    std::shared_ptr<const IAssetPreviewCpuPayload> render_payload;
    AssetPreviewError error;
    ModelPreviewCameraSettings model_camera;

    // Counts output even before completion pumping and while held by a GPU
    // bridge. Payload aliases retain the same lease, not a second charge.
    std::shared_ptr<PreviewMemoryLease> memory_lease;
    uint32_t gpu_deferrals = 0;
    uint32_t full_geometry_validations = 0;
    double validation_elapsed_ms = 0;

    bool ready_for_gpu() const noexcept {
        return state == AssetPreviewState::ReadyForGpu && !error.failed();
    }
};

struct AssetPreviewGpuPublication {
    uint32_t width=0,height=0;
    uint64_t ticket_id=0,timeline_target=0;
    bool upload_complete=false,published=false;
};
struct AssetPreviewQueryResult {
    AssetPreviewState state = AssetPreviewState::NotRequested;
    AssetPreviewHandle handle;
    AssetPreviewError error;
    std::uint64_t generation = 0;
    std::uint64_t ready_generation = 0;
    std::uint64_t in_flight_generation = 0;
    bool showing_stale_preview = false;
    // Immutable metadata prepared by a provider worker. Inspector code can
    // inspect this payload without performing artifact I/O on the UI thread.
    std::shared_ptr<const IAssetPreviewCpuPayload> metadata_payload;
    AssetPreviewGpuPublication gpu_publication;
};

using AssetPreviewQuery = std::function<AssetPreviewQueryResult(AssetPreviewRequest)>;
using AssetPreviewRetry = std::function<bool(AssetPreviewRequest,uint64_t)>;
using AssetPreviewTextureResolver = std::function<std::uint64_t(AssetPreviewHandle)>;
using AssetPreviewGpuConsumer = std::function<void(AssetPreviewCpuResult)>;

bool asset_preview_result_expired(
    const AssetPreviewRequest& current,
    const AssetPreviewCpuResult& result) noexcept;

const char* asset_preview_type_name(AssetPreviewType type) noexcept;
const char* asset_preview_state_name(AssetPreviewState state) noexcept;
AssetPreviewError classify_preview_error(AssetPreviewError error);
bool preview_request_retryable(const AssetPreviewQueryResult&) noexcept;

} // namespace sentwin::editor::preview
