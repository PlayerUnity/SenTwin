#pragma once

#include "../../assets/registry/AssetRegistryEntry.h"

#include <cstddef>
#include <compare>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace nexus::editor::preview {

class IAssetPreviewCpuPayload {
public:
    virtual ~IAssetPreviewCpuPayload() = default;
    virtual std::size_t estimated_bytes() const noexcept = 0;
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
};

enum class AssetPreviewPriority : std::uint8_t {
    Inspector = 0,
    ProjectVisible = 1,
    RecentlyVisible = 2,
    WarmCache = 3,
};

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
    bool realtime = false;
    ModelPreviewCameraSettings model_camera;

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

    bool failed() const noexcept {
        return type != AssetPreviewErrorType::None;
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

bool asset_preview_result_expired(
    const AssetPreviewRequest& current,
    const AssetPreviewCpuResult& result) noexcept;

const char* asset_preview_type_name(AssetPreviewType type) noexcept;
const char* asset_preview_state_name(AssetPreviewState state) noexcept;

} // namespace nexus::editor::preview
