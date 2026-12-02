#include "EditorCommandLine.h"

#include <string_view>

namespace sentwin::core {
namespace {

EditorCommandLineResult failure(
    EditorCommandLineError error,
    std::string message,
    std::string argument = {}) {
    EditorCommandLineResult result;
    result.error = error;
    result.message = std::move(message);
    result.offending_argument = std::move(argument);
    return result;
}

bool assign_project(
    EditorCommandLineResult& result,
    std::string_view utf8_path) {
    if (result.project_specified) {
        result = failure(
            EditorCommandLineError::DuplicateProjectArgument,
            "The --project argument may only be specified once",
            "--project");
        return false;
    }
    if (utf8_path.empty()) {
        result = failure(EditorCommandLineError::EmptyProjectPath,
            "The --project path cannot be empty", "--project");
        return false;
    }
    result.project_file = std::filesystem::u8path(utf8_path);
    result.project_specified = true;
    return true;
}

} // namespace

EditorCommandLineResult EditorCommandLine::parse(
    int argc,
    const char* const* argv) {
    std::vector<std::string> arguments;
    if (argc > 1 && argv != nullptr) {
        arguments.reserve(static_cast<size_t>(argc - 1));
        for (int index = 1; index < argc; ++index)
            arguments.emplace_back(argv[index] == nullptr ? "" : argv[index]);
    }
    return parse_arguments(arguments);
}

EditorCommandLineResult EditorCommandLine::parse_arguments(
    std::span<const std::string> arguments) {
    EditorCommandLineResult result;
    for (size_t index = 0; index < arguments.size(); ++index) {
        const std::string& argument = arguments[index];
        if (argument == "--startup-status" || argument == "--startup-token") {
            if (index + 1 >= arguments.size() || arguments[index + 1].empty() || arguments[index + 1].starts_with("--"))
                return failure(EditorCommandLineError::UnknownArgument, "Missing startup channel argument", argument);
            const auto value = arguments[++index];
            if (argument == "--startup-status" && result.startup_status.empty())
                result.startup_status = std::filesystem::u8path(value);
            else if (argument == "--startup-token" && result.startup_token.empty())
                result.startup_token = value;
            else return failure(EditorCommandLineError::UnknownArgument, "Duplicate startup channel argument", argument);
            continue;
        }
        if (argument == "--help" || argument == "-h") {
            result.help_requested = true;
            continue;
        }
        if (argument == "--project") {
            if (index + 1 >= arguments.size() ||
                arguments[index + 1].starts_with("--"))
                return failure(EditorCommandLineError::MissingProjectPath,
                    "The --project argument requires a .project path",
                    argument);
            if (!assign_project(result, arguments[++index])) return result;
            continue;
        }
        constexpr std::string_view prefix = "--project=";
        if (argument.starts_with(prefix)) {
            if (!assign_project(result,
                    std::string_view(argument).substr(prefix.size())))
                return result;
            continue;
        }
        return failure(EditorCommandLineError::UnknownArgument,
            "Unknown SenTwinEditor command-line argument: " + argument,
            argument);
    }
    if ((!result.startup_status.empty() || !result.startup_token.empty()) &&
        (!result.startup_status.is_absolute() || result.startup_token.size() != 32 ||
         result.startup_token.find_first_not_of("0123456789abcdef") != std::string::npos))
        return failure(EditorCommandLineError::UnknownArgument, "Invalid startup channel (absolute path and 32-digit token required)");
    return result;
}

const char* EditorCommandLine::error_name(EditorCommandLineError error) {
    switch (error) {
    case EditorCommandLineError::None: return "None";
    case EditorCommandLineError::MissingProjectPath: return "MissingProjectPath";
    case EditorCommandLineError::EmptyProjectPath: return "EmptyProjectPath";
    case EditorCommandLineError::DuplicateProjectArgument: return "DuplicateProjectArgument";
    case EditorCommandLineError::UnknownArgument: return "UnknownArgument";
    }
    return "Unknown";
}

std::string EditorCommandLine::help_text() {
    return
        "Usage: SenTwinEditor.exe [--project <path>] [--help]\n"
        "  --project <path>  Open a SenTwin .project file\n"
        "  --help            Show this help text\n";
}

} // namespace sentwin::core
