#include "../../src/editor/ProjectDirectoryCache.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>

namespace {

bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}

bool wait_for_cache(ProjectDirectoryCache& cache) {
    for (int attempt = 0; attempt < 500; ++attempt) {
        cache.update();
        if (!cache.rebuilding()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return false;
}

bool contains(
    const ProjectDirectoryCache& cache,
    const std::filesystem::path& directory,
    const std::filesystem::path& path) {
    for (const auto& entry : cache.entries(directory))
        if (entry.path.lexically_normal() == path.lexically_normal())
            return true;
    return false;
}

} // namespace

int main() {
    bool passed = true;
    const auto nonce =
        std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() /
        ("sentwin-project-cache-" + std::to_string(nonce));
    const std::filesystem::path models = root / "models";
    const std::filesystem::path materials = root / "materials";
    std::filesystem::create_directories(models);
    std::filesystem::create_directories(materials);
    const std::filesystem::path model = models / "car.fbx";
    std::ofstream(model).put('x');

    ProjectDirectoryCache cache;
    cache.set_root(root);
    passed &= require(
        wait_for_cache(cache),
        "Background Project directory rebuild did not complete");
    passed &= require(
        contains(cache, root, models) &&
        contains(cache, models, model),
        "Full Project directory cache did not preserve the directory tree");

    cache.remove(model);
    passed &= require(
        !contains(cache, models, model),
        "Model delete was not reflected in the Project cache immediately");

    const std::filesystem::path material = materials / "Red.mat";
    std::ofstream(material).put('x');
    cache.insert(material);
    passed &= require(
        contains(cache, materials, material),
        "Created asset was not inserted incrementally");

    const std::filesystem::path moved = models / "Red.mat";
    std::filesystem::rename(material, moved);
    cache.move(material, moved);
    passed &= require(
        !contains(cache, materials, material) &&
        contains(cache, models, moved),
        "Moved asset did not update both affected directories");

    const std::filesystem::path external = models / "external.obj";
    std::ofstream(external).put('x');
    cache.mark_dirty(models);
    const bool dirty_completed = wait_for_cache(cache);
    const bool external_found = contains(cache, models, external);
    if (!external_found) {
        std::cerr << "Cached model entries after dirty refresh:\n";
        for (const auto& entry : cache.entries(models))
            std::cerr << "  " << entry.path.string() << '\n';
    }
    passed &= require(
        dirty_completed && external_found,
        "Dirty directory was not refreshed in the background");

    const std::filesystem::path scripts = root / std::filesystem::path(L"脚本");
    std::filesystem::create_directories(scripts);
    const std::filesystem::path chinese_script =
        scripts / std::filesystem::path(L"玩家控制器.cs");
    std::ofstream(chinese_script).put('x');
    cache.insert(scripts);
    cache.insert(chinese_script);
    passed &= require(contains(cache, root, scripts) &&
        contains(cache, scripts, chinese_script),
        "Project directory cache did not preserve a Chinese C# Script path");
    const std::filesystem::path renamed_script = scripts / "PlayerController.cs";
    std::filesystem::rename(chinese_script, renamed_script);
    cache.move(chinese_script, renamed_script);
    passed &= require(!contains(cache, scripts, chinese_script) &&
        contains(cache, scripts, renamed_script),
        "C# Script rename did not update the Project directory cache");
    std::filesystem::remove(renamed_script);
    cache.remove(renamed_script);
    passed &= require(!contains(cache, scripts, renamed_script),
        "Deleted C# Script remained in the Project directory cache");

    std::error_code error;
    std::filesystem::remove_all(root, error);
    return passed ? 0 : 1;
}
