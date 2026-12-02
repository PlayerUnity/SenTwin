#pragma once
#include "AssetPreviewTypes.h"
#include "../EditorI18n.h"

namespace sentwin::editor::preview {
inline const char* preview_status_text(const AssetPreviewQueryResult& q) {
    if(q.error.type==AssetPreviewErrorType::GenerationExpired)return i18n::text("Preview outdated");
    if(q.error.type==AssetPreviewErrorType::AssetMissing || q.error.type==AssetPreviewErrorType::ArtifactMissing)
        return i18n::text("Preview missing");
    switch(q.state) {
    case AssetPreviewState::Failed:return i18n::text("Preview failed");
    case AssetPreviewState::Waiting:case AssetPreviewState::Queued:return i18n::text("Preview waiting");
    case AssetPreviewState::Preparing:return i18n::text("Preview preparing");
    case AssetPreviewState::ReadyForGpu:case AssetPreviewState::Rendering:return i18n::text("Preview waiting for GPU");
    case AssetPreviewState::Ready:return i18n::text("Preview ready");
    case AssetPreviewState::Cancelled:return i18n::text("Preview cancelled");
    case AssetPreviewState::Stale:return i18n::text("Preview outdated");
    default:return i18n::text("Preview not requested");
    }
}
inline const char* preview_reason_text(const AssetPreviewError& e) {
    switch(e.type) {
    case AssetPreviewErrorType::AssetMissing:case AssetPreviewErrorType::ArtifactMissing:return i18n::text("Preview resource or artifact is missing.");
    case AssetPreviewErrorType::BudgetExceeded:return i18n::text("Preview exceeds a hard budget limit.");
    case AssetPreviewErrorType::CapacityUnavailable:return i18n::text("Preview capacity is temporarily unavailable.");
    case AssetPreviewErrorType::AdmissionSuppressed:return i18n::text("Preview admission is cooling down after failure eviction.");
    case AssetPreviewErrorType::ResourcePending:return i18n::text("Preview is waiting for resource readiness.");
    case AssetPreviewErrorType::TemporaryUnavailable:return i18n::text("Temporary preview failure.");
    case AssetPreviewErrorType::DecodeFailed:case AssetPreviewErrorType::InvalidRequest:return i18n::text("Preview data or request is invalid.");
    case AssetPreviewErrorType::InternalError:return i18n::text("Preview preparation or upload failed.");
    case AssetPreviewErrorType::UnsupportedType:return i18n::text("Preview type is unsupported.");
    default:return "";
    }
}
inline const char* preview_recovery_text(AssetPreviewRecovery recovery) {
    switch(recovery) {
    case AssetPreviewRecovery::ResourceChangeOrRetry:return i18n::text("Restore or update the resource, or retry explicitly.");
    case AssetPreviewRecovery::ExplicitRetry:return i18n::text("Retry explicitly; visible queries do not restart this request.");
    case AssetPreviewRecovery::BudgetConfigurationOrRetry:return i18n::text("Change preview budget configuration, or retry explicitly.");
    case AssetPreviewRecovery::CapacityThenRetry:return i18n::text("Free preview capacity, then retry explicitly.");
    case AssetPreviewRecovery::CooldownOrRetry:return i18n::text("Wait for the admission cooldown, or retry explicitly.");
    case AssetPreviewRecovery::Lifecycle:return i18n::text("Retry explicitly to resume the cancelled preview.");
    case AssetPreviewRecovery::ExistingGpuRequest:return i18n::text("The existing GPU request resumes automatically; no preparation retry.");
    default:return "";
    }
}
}
