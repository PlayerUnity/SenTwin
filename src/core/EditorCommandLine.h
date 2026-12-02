#pragma once

#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace sentwin::core {

enum class EditorCommandLineError : uint8_t {
    None,
    MissingProjectPath,
    EmptyProjectPath,
    DuplicateProjectArgument,
    UnknownArgument,
};

struct EditorCommandLineResult {
    std::filesystem::path project_file;
    bool project_specified = false;
    bool help_requested = false;
    std::filesystem::path startup_status;
    std::string startup_token;
    EditorCommandLineError error = EditorCommandLineError::None;
    std::string message;
    std::string offending_argument;

    bool success() const { return error == EditorCommandLineError::None; }
};

class EditorCommandLine {
public:
    static EditorCommandLineResult parse(
        int argc,
        const char* const* argv);
    static EditorCommandLineResult parse_arguments(
        std::span<const std::string> arguments);
    static const char* error_name(EditorCommandLineError error);
    static std::string help_text();
};

} // namespace sentwin::core
