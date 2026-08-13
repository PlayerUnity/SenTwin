#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace nexus::hub {

struct EditorInstallationId {
    std::string value;

    bool empty() const noexcept { return value.empty(); }
    friend bool operator==(const EditorInstallationId&,
        const EditorInstallationId&) = default;
};

enum class EditorInstallationValidationState : uint8_t {
    Unchecked,
    Valid,
    InvalidId,
    InvalidVersion,
    InvalidPath,
    ExecutableOutsideInstallation,
    ExecutableMissing,
    PlatformMismatch,
    ArchitectureMismatch,
};

enum class EditorPlatform : uint8_t {
    Unknown,
    Windows,
    Linux,
};

enum class EditorArchitecture : uint8_t {
    Unknown,
    X64,
    Arm64,
};

struct EditorInstallation {
    EditorInstallationId editor_id;
    std::string editor_version;
    std::filesystem::path installation_root;
    std::filesystem::path editor_executable;
    EditorPlatform platform = EditorPlatform::Unknown;
    EditorArchitecture architecture = EditorArchitecture::Unknown;
    std::chrono::system_clock::time_point installed_time{};
    std::chrono::system_clock::time_point last_validated_time{};
    EditorInstallationValidationState validation_state =
        EditorInstallationValidationState::Unchecked;
    std::string error_message;
    std::string build_type;
    bool development_candidate = false;
    bool managed_installation = false;
    std::filesystem::path integrity_marker;
};

struct EditorInstallationValidationResult {
    EditorInstallationValidationState state =
        EditorInstallationValidationState::Unchecked;
    std::string error_message;

    bool valid() const noexcept {
        return state == EditorInstallationValidationState::Valid;
    }
};

bool is_valid_semantic_version(std::string_view version) noexcept;

EditorInstallationValidationResult validate_editor_installation(
    EditorInstallation& installation,
    EditorPlatform required_platform = EditorPlatform::Unknown,
    EditorArchitecture required_architecture = EditorArchitecture::Unknown);

} // namespace nexus::hub
