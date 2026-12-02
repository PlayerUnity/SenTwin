#include "../../src/hub/HubApplication.h"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>

namespace {

class FakeHubPlatform final : public sentwin::hub::IHubPlatform {
public:
    bool create_window(uint32_t, uint32_t, std::string* error) override {
        create_called = true;
        if (!create_succeeds) {
            if (error) *error = "simulated window failure";
            return false;
        }
        return true;
    }
    bool initialize_ui(
        const sentwin::hub::HubUiInitialization& settings,
        std::string*) override {
        ui_initialize_called = true;
        initialized_dark = settings.dark_theme;
        return true;
    }
    bool should_close() const override { return close_requested; }
    void process_events() override {
        process_called = true;
        close_requested = ++event_count >= frames_to_run;
    }
    sentwin::hub::HubUiActions render_ui(
        const sentwin::hub::HubUiFrame& frame) override {
        render_called = true;
        total_project_count = frame.total_project_count;
        notice_count = frame.notices == nullptr ? 0 : frame.notices->size();
        current_log_file = frame.current_log_file;
        languages.push_back(frame.language);
        themes.push_back(frame.dark_theme);
        scans.push_back(frame.automatic_editor_scan);
        const size_t index = languages.size() - 1;
        return index < planned_actions.size() ? planned_actions[index] : sentwin::hub::HubUiActions{};
    }
    void framebuffer_size(uint32_t& width, uint32_t& height) const override {
        width = 1024;
        height = 640;
    }
    void shutdown_ui() override { ui_shutdown_called = true; }
    void destroy_window() override { destroy_called = true; }
    void show_error(const std::string&, const std::string& message) override {
        shown_error = message;
    }
    sentwin::hub::HubShellResult show_in_file_manager(
        const std::filesystem::path& path) override {
        return {sentwin::hub::HubShellError::None, {}, path, {}, true};
    }
    sentwin::hub::HubShellResult copy_project_path(
        const std::filesystem::path& path) override {
        return {sentwin::hub::HubShellError::None, {}, path, {}, true};
    }
    sentwin::hub::HubShellResult reveal_log_file(
        const std::filesystem::path& path) override {
        return {sentwin::hub::HubShellError::None, {}, path, {}, true};
    }
    std::optional<std::filesystem::path> choose_project_file(
        std::string*) override {
        return std::nullopt;
    }
    std::optional<std::filesystem::path> choose_directory(
        std::string*) override {
        return std::nullopt;
    }

    bool create_succeeds = true;
    mutable bool close_requested = false;
    bool create_called = false;
    bool ui_initialize_called = false;
    bool process_called = false;
    bool render_called = false;
    bool ui_shutdown_called = false;
    bool destroy_called = false;
    std::string shown_error;
    size_t total_project_count = 0;
    size_t notice_count = 0;
    std::filesystem::path current_log_file;
    int frames_to_run = 1, event_count = 0;
    bool initialized_dark = false;
    std::vector<sentwin::hub::HubUiActions> planned_actions;
    std::vector<std::string> languages;
    std::vector<bool> themes, scans;
};

void touch(const std::filesystem::path& path) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary).put('\0');
}

void create_runtime_layout(const std::filesystem::path& root) {
    std::filesystem::create_directories(root / "assets/editor/fonts");
    std::filesystem::create_directories(root / "assets/editor/icons");
    std::filesystem::create_directories(root / "assets/editor/hub");
    std::filesystem::create_directories(root / "shaders");
    std::filesystem::create_directories(root / "Templates/Empty");
    touch(root / "assets/editor/fonts/Inter-Regular.otf");
    touch(root / "assets/editor/icons/sentwin.ico");
    for (const auto* shader : {"mesh.vert.spv", "mesh.frag.spv",
             "hiz_build.comp.spv", "occlusion_cull.comp.spv"})
        touch(root / "shaders" / shader);
    std::ofstream(root / "Templates/Empty/Template.json") <<
        R"({"TemplateId":"Empty","DisplayName":"Empty","Description":"Empty Project","FormatVersion":1})";
}

void create_hub_layout(const std::filesystem::path& root) {
    std::filesystem::create_directories(root / "Resources/fonts");
    std::filesystem::create_directories(root / "Resources/icons");
    touch(root / "Resources/fonts/Inter-Regular.otf");
    touch(root / "Resources/icons/sentwin.ico");
}

sentwin::hub::HubApplicationOptions make_options(
    const std::filesystem::path& root,
    bool create_editor = true) {
    const auto installation = root / "Installation";
    const auto hub_installation = installation / "Hub";
    const auto editor_installation = installation / "Editors/0.1.0";
    create_hub_layout(hub_installation);
    create_runtime_layout(editor_installation);
#ifdef _WIN32
    const auto hub = hub_installation / "SenTwinHub.exe";
    const auto editor = editor_installation / "SenTwinEditor.exe";
#else
    const auto hub = hub_installation / "SenTwinHub";
    const auto editor = editor_installation / "SenTwinEditor";
#endif
    touch(hub);
    if (create_editor) touch(editor);
    sentwin::hub::HubApplicationOptions options;
    options.hub_executable = hub;
    options.user_data = sentwin::core::HubUserDataContext::
        from_windows_local_app_data(root / "UserData");
    return options;
}

} // namespace

int main() {
    const auto root = std::filesystem::temp_directory_path() /
        "SenTwinHubApplicationTests";
    std::filesystem::remove_all(root);

    {
        FakeHubPlatform platform;
        auto options = make_options(root / "StartupFailure", false);
        const auto expected_log_root =
            options.user_data.root / "Logs";
        sentwin::hub::HubApplication application(std::move(options), platform);
        assert(application.run() == 0);
        assert(platform.create_called && platform.render_called);
        assert(platform.shown_error.empty());
        assert(std::filesystem::is_directory(expected_log_root));
        assert(std::filesystem::directory_iterator(expected_log_root) !=
            std::filesystem::directory_iterator{});
    }

    {
        FakeHubPlatform platform;
        auto options = make_options(root / "DamagedConfiguration");
        std::filesystem::create_directories(
            options.user_data.recent_projects_file.parent_path());
        std::ofstream(options.user_data.recent_projects_file,
            std::ios::binary | std::ios::trunc) << "{ damaged";
        sentwin::hub::HubApplication application(std::move(options), platform);
        assert(application.run() == 0);
        assert(platform.create_called && platform.render_called);
        assert(platform.shown_error.empty());
        assert(platform.total_project_count == 0);
        assert(platform.notice_count >= 1);
    }

    {
        FakeHubPlatform platform;
        auto options = make_options(root / std::filesystem::path(
            L"\u4e2d\u6587 NormalShutdown"));
        const auto settings = options.user_data.root /
            "HubSettings.json";
        const auto expected_logs_root = options.user_data.root / "Logs";
        const auto unrelated_project_logs = root / "UserProject/Logs";
        std::filesystem::create_directories(unrelated_project_logs);
        sentwin::hub::HubApplication application(std::move(options), platform);
        assert(application.run() == 0);
        assert(platform.ui_initialize_called);
        assert(platform.process_called && platform.render_called);
        assert(platform.ui_shutdown_called && platform.destroy_called);
        assert(std::filesystem::is_regular_file(settings));
        assert(platform.current_log_file.parent_path() == expected_logs_root);
        assert(platform.current_log_file.parent_path() != unrelated_project_logs);
        std::ifstream log(platform.current_log_file, std::ios::binary);
        const std::string content((std::istreambuf_iterator<char>(log)), {});
        assert(content.find("Hub.Startup: lifecycle started") !=
            std::string::npos);
        // The Hub may close before its optional background template scan starts.
        // Shutdown is valid in that case; requiring its log makes this test race.
        assert(content.find("Hub.Startup: lifecycle completed normally") !=
            std::string::npos);
    }

    {
        const auto settings_root = root / L"中文 Settings Persistence";
        const auto settings_file = make_options(settings_root).user_data.root / "HubSettings.json";
        FakeHubPlatform platform; platform.frames_to_run = 3;
        sentwin::hub::HubUiActions first, second;
        first.language = "en"; first.dark_theme = false; first.automatic_editor_scan = false;
        second.dark_theme = true;
        platform.planned_actions = {first, second};
        sentwin::hub::HubApplication application(make_options(settings_root), platform);
        assert(application.run() == 0);
        assert(platform.languages == std::vector<std::string>({"zh", "en", "en"}));
        assert(platform.themes == std::vector<bool>({true, false, true}));
        assert(platform.scans == std::vector<bool>({true, false, false}));
        std::ifstream saved(settings_file);
        const auto document = nlohmann::json::parse(saved);
        saved.close();
        assert(document["Language"] == "en" && document["DarkTheme"] == true && document["AutomaticEditorScan"] == false);
        assert(!std::filesystem::exists(std::filesystem::path(settings_file).concat(".tmp")));
        FakeHubPlatform reopened;
        sentwin::hub::HubApplication reload(make_options(settings_root), reopened);
        assert(reload.run() == 0);
        assert(reopened.languages.front() == "en" && reopened.themes.front() && !reopened.scans.front());
        assert(reopened.initialized_dark);
    }
    for (const std::string damaged : {std::string("{ invalid"), std::string("{\"FormatVersion\":99}"), std::string("{\"DarkTheme\":\"not-a-bool\"}")}) {
        const auto case_root = root / ("DamagedSettings" + std::to_string(damaged.size()));
        auto options = make_options(case_root);
        const auto settings = options.user_data.root / "HubSettings.json";
        std::filesystem::create_directories(settings.parent_path());
        std::ofstream(settings) << damaged;
        FakeHubPlatform platform;
        sentwin::hub::HubApplication application(std::move(options), platform);
        assert(application.run() == 0);
        assert(platform.languages.front() == "zh" && platform.themes.front() && platform.scans.front());
        assert(platform.shown_error.empty());
    }
    std::filesystem::remove_all(root);
    std::cout << "HubApplication tests passed\n";
    return 0;
}
