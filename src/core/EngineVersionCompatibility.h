#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <charconv>
#include "BuildVersion.h"

namespace sentwin::core {

enum class EngineVersionCompatibility : uint8_t {
    Compatible,
    Warning,
    Incompatible,
};

struct EngineVersionCompatibilityResult {
    EngineVersionCompatibility compatibility =
        EngineVersionCompatibility::Incompatible;
    std::string project_version;
    std::string editor_version;
    std::string reason;
};

constexpr std::string_view current_hub_version() {
    return build::HubVersion;
}
constexpr std::string_view current_editor_version() {
    return build::EditorVersion;
}
constexpr std::string_view current_engine_version() {
    return build::EngineVersion;
}

struct SemanticVersion {
    uint32_t major = 0;
    uint32_t minor = 0;
    uint32_t patch = 0;
};

inline bool parse_semantic_version(
    std::string_view value, SemanticVersion& output) {
    const size_t first = value.find('.');
    const size_t second = first == std::string_view::npos
        ? first : value.find('.', first + 1);
    if (first == std::string_view::npos || second == std::string_view::npos ||
        value.find('.', second + 1) != std::string_view::npos)
        return false;
    const auto component = [](std::string_view text, uint32_t& number) {
        if (text.empty() || (text.size() > 1 && text.front() == '0')) return false;
        const auto parsed = std::from_chars(
            text.data(), text.data() + text.size(), number);
        return parsed.ec == std::errc{} &&
            parsed.ptr == text.data() + text.size();
    };
    return component(value.substr(0, first), output.major) &&
        component(value.substr(first + 1, second - first - 1), output.minor) &&
        component(value.substr(second + 1), output.patch);
}

inline bool is_valid_semantic_version(std::string_view value) {
    SemanticVersion parsed;
    return parse_semantic_version(value, parsed);
}

inline EngineVersionCompatibilityResult check_engine_version_compatibility(
    std::string_view project_version,
    std::string_view editor_version = current_editor_version()) {
    EngineVersionCompatibilityResult result;
    result.project_version = project_version;
    result.editor_version = editor_version;
    if (project_version.empty()) {
        result.compatibility = EngineVersionCompatibility::Warning;
        result.reason = "Project does not declare an EngineVersion";
        return result;
    }
    SemanticVersion project;
    SemanticVersion editor;
    if (!parse_semantic_version(project_version, project) ||
        !parse_semantic_version(editor_version, editor)) {
        result.reason = "EngineVersion is not a supported major.minor.patch value";
        return result;
    }
    if (project.major != editor.major || project.minor != editor.minor) {
        result.reason = "Project major/minor version is incompatible with this SenTwinEditor";
        return result;
    }
    if (project.patch != editor.patch) {
        result.compatibility = EngineVersionCompatibility::Warning;
        result.reason = "Project patch version differs from this SenTwinEditor";
        return result;
    }
    result.compatibility = EngineVersionCompatibility::Compatible;
    result.reason = "Project and SenTwinEditor versions match";
    return result;
}

inline EngineVersionCompatibilityResult check_editor_version_range(
    std::string_view editor_version,
    std::string_view minimum_version,
    std::string_view maximum_version) {
    EngineVersionCompatibilityResult result;
    result.editor_version = editor_version;
    SemanticVersion editor;
    if (!parse_semantic_version(editor_version, editor)) {
        result.reason = "Editor version is not a supported major.minor.patch value";
        return result;
    }
    const auto less = [](const SemanticVersion& left, const SemanticVersion& right) {
        if (left.major != right.major) return left.major < right.major;
        if (left.minor != right.minor) return left.minor < right.minor;
        return left.patch < right.patch;
    };
    if (!minimum_version.empty()) {
        SemanticVersion minimum;
        if (!parse_semantic_version(minimum_version, minimum)) {
            result.reason = "MinimumEditorVersion is invalid";
            return result;
        }
        if (less(editor, minimum)) {
            result.reason = "Template requires SenTwin Editor " +
                std::string(minimum_version) + " or newer";
            return result;
        }
    }
    if (!maximum_version.empty()) {
        SemanticVersion maximum;
        if (!parse_semantic_version(maximum_version, maximum)) {
            result.reason = "MaximumEditorVersion is invalid";
            return result;
        }
        if (less(maximum, editor)) {
            result.reason = "Template supports SenTwin Editor up to " +
                std::string(maximum_version);
            return result;
        }
    }
    result.compatibility = EngineVersionCompatibility::Compatible;
    result.reason = "Template supports the selected SenTwin Editor";
    return result;
}

} // namespace sentwin::core
