#include "editor/ProjectDirectoryDisplayList.h"
#include "editor/AssetGridLayout.h"
#include <chrono>
#include <fstream>
#include <iostream>
#include <thread>

int main() {
    int failures = 0;
    auto check = [&](bool value, const char* message) { if (!value) { ++failures; std::cerr << message << '\n'; } };
    const auto root = std::filesystem::temp_directory_path() /
        ("sentwin-display-list-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const auto assets = root / "Assets", other = root / "Other";
    std::filesystem::create_directories(assets / "zfolder");
    std::filesystem::create_directories(other);
    std::ofstream(assets / "z.png").put('x');
    std::ofstream(assets / "a.png").put('x');
    std::ofstream(assets / "a.png.meta").put('x');
    ProjectDirectoryCache cache;
    cache.set_root(root);
    auto wait = [&] {
        for (int i = 0; i < 1000 && cache.rebuilding(); ++i) {
            cache.update(); std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        check(!cache.rebuilding(), "Background scan timed out");
    };
    wait();
    ProjectDirectoryDisplayList display;
    int resolutions = 0;
    auto resolve = [&](const auto& path) { ++resolutions; return path.filename() == "a.png" ? std::string("asset-a") : std::string{}; };
    const auto& first = display.query(cache, root, assets, "", resolve);
    check(first.size() == 3 && first[0].directory && first[1].name == "a.png" && first[2].name == "z.png", "Deterministic folder-first sorting failed");
    const auto* storage = first.data();
    const auto before = resolutions;
    for (int i = 0; i < 100; ++i) display.query(cache, root, assets, "", resolve);
    check(display.rebuild_count == 1 && display.cache_hit_count == 100 && resolutions == before &&
        display.query(cache, root, assets, "", resolve).data() == storage, "Unchanged list not reused");
    const auto asset_generation = cache.generation(assets);
    std::ofstream(other / "new.txt").put('x'); cache.insert(other / "new.txt");
    display.query(cache, root, assets, "", resolve);
    check(cache.generation(assets) == asset_generation && display.rebuild_count == 1, "Unrelated directory rebuilt current display");
    cache.notify_content_changed(assets); // Registry identity/content published after import.
    display.query(cache, root, assets, "", resolve);
    check(display.rebuild_count == 2, "Import/content publication did not invalidate local display");
    const auto& filtered = display.query(cache, root, assets, "A.PNG", resolve);
    check(filtered.size() == 1 && filtered[0].identity.value == "asset-a", "Search or UUID identity failed");
    ProjectPanelState state; state.reset("project", root);
    state.select(filtered[0].identity);
    state.select(*ProjectPanelState::identity(root, other / "new.txt"), true);
    const auto id = filtered[0].identity;
    std::filesystem::remove(assets / "a.png"); cache.remove(assets / "a.png"); state.remove_selection(id);
    check(display.query(cache, root, assets, "A.PNG", resolve).empty(), "Deleted entry remained visible");
    check(state.selected_assets.size() == 1 && !state.selection_anchor && state.primary_asset != id, "Deletion selection cleanup failed");
    const auto other_generation = cache.generation(other);
    const auto unchanged = cache.generation(assets);
    const auto child_generation = cache.generation(assets / "zfolder");
    std::ofstream(assets / "zfolder/child.txt").put('x');
    cache.mark_dirty(assets); wait();
    check(cache.generation(assets) == unchanged && cache.generation(other) == other_generation,
        "Unchanged local refresh changed content generations");
    check(cache.generation(assets / "zfolder") == child_generation,
        "Local refresh recursively rebuilt unrelated child directory");
    std::ofstream(assets / "external.txt").put('x'); cache.mark_dirty(assets); wait();
    check(cache.generation(assets) != unchanged && cache.generation(other) == other_generation,
        "Local refresh affected unrelated directory");
    const auto old_assets_version = cache.generation(assets);
    const auto old_other_version = cache.generation(other);
    std::filesystem::rename(assets / "z.png", other / "renamed.png");
    cache.move(assets / "z.png", other / "renamed.png"); wait();
    check(cache.generation(assets) != old_assets_version && cache.generation(other) != old_other_version,
        "Move did not invalidate both affected directories");
    const auto stable = cache.generation(other); cache.request_full_rebuild(); wait();
    check(cache.generation(other) == stable, "Unchanged full refresh invalidated every directory");
    std::filesystem::create_directories(assets / "new-folder");
    std::ofstream(assets / "new-folder/file.txt").put('x');
    cache.insert(assets / "new-folder"); wait();
    check(cache.entries(assets / "new-folder").size() == 1 && cache.generation(other) == stable,
        "New directory was not populated locally");
    // The owned display values must survive replacement of the underlying cache.
    display.query(cache, root, other, "", resolve);
    const auto saved = display.query(cache, root, other, "", resolve)[0];
    cache.set_root(other);
    cache.set_root(assets); wait();
    check(cache.entries(other).empty() && !cache.entries(assets).empty(),
        "Old root background result was published after project switch");
    check(!saved.name.empty() && !saved.path.empty(), "Display holds invalid cache pointers");
    // Acceptance fixture: use the existing background cache, never a per-frame scan.
    const auto large = root / "large-directory";
    std::filesystem::create_directories(large);
    constexpr size_t item_count = 10000;
    for (size_t i = 0; i < item_count; ++i)
        std::ofstream(large / ("asset-" + std::to_string(i) + ".txt")).put('x');
    cache.set_root(large); wait();
    ProjectDirectoryDisplayList stress_display;
    const auto begin = std::chrono::steady_clock::now();
    const auto& stress_items = stress_display.query(cache, large, large, "");
    const auto rebuild_ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - begin).count();
    check(stress_items.size() == item_count, "Large directory incomplete");
    const auto* stress_storage = stress_items.data();
    size_t max_visible = 0;
    const auto frame_begin = std::chrono::steady_clock::now();
    for (size_t frame = 0; frame < 120; ++frame) {
        const auto& items = stress_display.query(cache, large, large, "");
        check(items.data() == stress_storage, "Scrolling rebuilt directory storage");
        AssetGridLayoutInput input;
        input.available_width = 960;
        input.item_count = items.size();
        const auto grid = AssetGridLayout::calculate(input);
        const auto visible = grid.visible_range(frame * 112.0, 600);
        max_visible = std::max(max_visible, visible.end_item - visible.first_item);
    }
    const auto frame_ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - frame_begin).count() / 120;
    check(stress_display.rebuild_count == 1 && stress_display.cache_hit_count == 120,
        "Large directory scrolling did not reuse versioned list");
    check(max_visible < 100, "Virtual grid visited too many cells");
    std::cout << "AcceptanceFixture DirectoryEntries=" << item_count
              << " Frames=120 MaxVisibleCells=" << max_visible
              << " ListRebuilds=" << stress_display.rebuild_count
              << " ListCacheHits=" << stress_display.cache_hit_count
              << " InitialListBuildMs=" << rebuild_ms
              << " CachedListAndLayoutMsPerFrame=" << frame_ms
              << " ActualEditorUiBuildMs=UNVERIFIED\n";
    std::error_code error; std::filesystem::remove_all(root, error);
    return failures ? 1 : 0;
}
