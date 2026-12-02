#include "../../src/core/EditorCommandLine.h"

#include <iostream>

namespace {
void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

std::string utf8_string(std::u8string_view value) {
    return {reinterpret_cast<const char*>(value.data()), value.size()};
}
}

int main() {
    using sentwin::core::EditorCommandLine;
    using sentwin::core::EditorCommandLineError;

    const std::vector<std::string> separated_args{
        "--project", "D:\\SenTwin Projects\\Factory\\Factory.project"};
    const auto separated = EditorCommandLine::parse_arguments(separated_args);
    require(separated.success() && separated.project_specified,
            "Separated --project argument was not parsed");
    require(separated.project_file == std::filesystem::path(
                "D:\\SenTwin Projects\\Factory\\Factory.project"),
            "Project path containing spaces was changed");

    const std::vector<std::string> equals_args{
        "--project=Projects/Factory/Factory.project"};
    const auto equals = EditorCommandLine::parse_arguments(equals_args);
    require(equals.success() && equals.project_file ==
                std::filesystem::path("Projects/Factory/Factory.project") &&
                equals.project_file.is_relative(),
            "--project=<path> or relative path was not preserved");

    const std::string unicode_path = utf8_string(
        u8"D:\\SenTwin项目\\数字孪生\\数字孪生.project");
    const std::vector<std::string> unicode_args{"--project", unicode_path};
    const auto unicode = EditorCommandLine::parse_arguments(unicode_args);
    require(unicode.success() &&
                unicode.project_file == std::filesystem::u8path(unicode_path),
            "Unicode Project path was not preserved");

    const std::vector<std::string> help_args{"--help"};
    const auto help = EditorCommandLine::parse_arguments(help_args);
    require(help.success() && help.help_requested &&
                !EditorCommandLine::help_text().empty(),
            "--help was not parsed");

    const std::vector<std::string> missing_args{"--project"};
    require(EditorCommandLine::parse_arguments(missing_args).error ==
                EditorCommandLineError::MissingProjectPath,
            "Missing Project path classification is invalid");

    const std::vector<std::string> empty_args{"--project="};
    require(EditorCommandLine::parse_arguments(empty_args).error ==
                EditorCommandLineError::EmptyProjectPath,
            "Empty Project path classification is invalid");

    const std::vector<std::string> unknown_args{"--renderer=vulkan"};
    const auto unknown = EditorCommandLine::parse_arguments(unknown_args);
    require(unknown.error == EditorCommandLineError::UnknownArgument &&
                unknown.offending_argument == "--renderer=vulkan",
            "Unknown argument classification is invalid");

    const std::vector<std::string> duplicate_args{
        "--project", "A.project", "--project=B.project"};
    require(EditorCommandLine::parse_arguments(duplicate_args).error ==
                EditorCommandLineError::DuplicateProjectArgument,
            "Duplicate Project argument classification is invalid");

    const char* argv[]{"SenTwinEditor.exe", "--project", "Relative.project"};
    const auto argc_result = EditorCommandLine::parse(3, argv);
    require(argc_result.success() && argc_result.project_specified,
            "argc/argv parser did not skip the executable name");

    const auto channel_path = (std::filesystem::temp_directory_path() / L"启动 通道.json").u8string();
    const std::vector<std::string> startup_args{"--startup-status",
        std::string(channel_path.begin(), channel_path.end()), "--startup-token", std::string(32, 'a')};
    require(EditorCommandLine::parse_arguments(startup_args).success(), "Unicode startup path rejected");
    require(!EditorCommandLine::parse_arguments(std::vector<std::string>{"--startup-status", "relative.json"}).success(), "Incomplete channel accepted");
    auto duplicate_startup = startup_args;
    duplicate_startup.insert(duplicate_startup.end(), {"--startup-token", std::string(32, 'b')});
    require(!EditorCommandLine::parse_arguments(duplicate_startup).success(), "Duplicate token accepted");
    std::cout << "EditorCommandLine tests passed\n";
    return 0;
}
