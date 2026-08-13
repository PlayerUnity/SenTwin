#include "../../src/core/HubUserDataContext.h"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>

int main() {
    using nexus::core::HubUserDataContext;
    const auto root = std::filesystem::temp_directory_path() /
        L"Nexus Hub User Data \u4e2d\u6587 Tests";
    std::filesystem::remove_all(root);
    const auto context = HubUserDataContext::from_windows_local_app_data(root);
    assert(context.root == std::filesystem::absolute(
        root / "NexusEngine/Hub").lexically_normal());
    assert(context.settings_file.parent_path() == context.root);
    assert(context.installed_editors_file.parent_path() == context.root);
    assert(context.recent_projects_file.parent_path() == context.root);
    assert(context.logs_root.parent_path() == context.root);
    std::string error;
    assert(context.ensure_writable_directories(&error));

    const auto legacy = root / "NexusEngine/Editor";
    std::filesystem::create_directories(legacy);
    std::ofstream(legacy / "RecentProjects.json") << "legacy";
    std::ofstream(legacy / "Unknown.cache") << "do not migrate";
    assert(context.migrate_recognized_legacy_files(legacy, &error));
    assert(std::filesystem::is_regular_file(context.recent_projects_file));
    assert(std::filesystem::is_regular_file(legacy / "RecentProjects.json"));
    assert(!std::filesystem::exists(context.root / "Unknown.cache"));

    const auto blocked = HubUserDataContext::from_windows_local_app_data(
        root / "Blocked");
    std::filesystem::create_directories(blocked.root);
    std::ofstream(blocked.logs_root) << "file blocks directory";
    assert(!blocked.ensure_writable_directories());
    std::filesystem::remove_all(root);
    std::cout << "HubUserDataContext tests passed\n";
    return 0;
}
