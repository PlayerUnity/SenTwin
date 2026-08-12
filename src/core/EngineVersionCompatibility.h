#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <charconv>

namespace nexus::core {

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

constexpr std::string_view current_editor_version() { return "0.1.0"; }

inline EngineVersionCompatibilityResult check_engine_version_compatibility(
    std::string_view project_version,
    std::string_view editor_version = current_editor_version()) {
    struct Version { uint32_t major = 0, minor = 0, patch = 0; };
    const auto parse = [](std::string_view value, Version& output) {
        const size_t first = value.find('.');
        const size_t second = first == std::string_view::npos
            ? first : value.find('.', first + 1);
        if (first == std::string_view::npos ||
            second == std::string_view::npos ||
            value.find('.', second + 1) != std::string_view::npos)
            return false;
        const auto component = [](std::string_view text, uint32_t& number) {
            if (text.empty()) return false;
            const auto parsed = std::from_chars(
                text.data(), text.data() + text.size(), number);
            return parsed.ec == std::errc{} &&
                parsed.ptr == text.data() + text.size();
        };
        return component(value.substr(0, first), output.major) &&
            component(value.substr(first + 1, second - first - 1),
                output.minor) &&
            component(value.substr(second + 1), output.patch);
    };
    EngineVersionCompatibilityResult result;
    result.project_version = project_version;
    result.editor_version = editor_version;
    if (project_version.empty()) {
        result.compatibility = EngineVersionCompatibility::Warning;
        result.reason = "Project does not declare an EngineVersion";
        return result;
    }
    Version project;
    Version editor;
    if (!parse(project_version, project) || !parse(editor_version, editor)) {
        result.reason = "EngineVersion is not a supported major.minor.patch value";
        return result;
    }
    if (project.major != editor.major || project.minor != editor.minor) {
        result.reason = "Project major/minor version is incompatible with this NexusEditor";
        return result;
    }
    if (project.patch != editor.patch) {
        result.compatibility = EngineVersionCompatibility::Warning;
        result.reason = "Project patch version differs from this NexusEditor";
        return result;
    }
    result.compatibility = EngineVersionCompatibility::Compatible;
    result.reason = "Project and NexusEditor versions match";
    return result;
}

} // namespace nexus::core
