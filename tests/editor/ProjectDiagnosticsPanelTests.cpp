#include "editor/ProjectDiagnosticsPanel.h"
#include "editor/EditorI18n.h"
#include "editor/EditorTheme.h"
#include <imgui_internal.h>
#include <cstdlib>
#include <iostream>
#include <vector>

namespace {
void check(bool value, const char* message) {
    if (!value) { std::cerr << message << '\n'; std::exit(1); }
}
void acknowledge_textures() {
    for (auto* texture : ImGui::GetPlatformIO().Textures) {
        if (texture->Status == ImTextureStatus_WantCreate) texture->SetTexID(1);
        if (texture->Status == ImTextureStatus_WantCreate || texture->Status == ImTextureStatus_WantUpdates)
            texture->SetStatus(ImTextureStatus_OK);
    }
}
}

int main() {
    using namespace sentwin::editor;
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1200, 1000};
    io.DeltaTime = 1.0f / 60;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    ImGui::GetPlatformIO().Renderer_TextureMaxWidth = 4096;
    ImGui::GetPlatformIO().Renderer_TextureMaxHeight = 4096;
    io.Fonts->AddFontDefault();
    EditorTheme::apply();
    ProjectDiagnosticsPanel panel;
    DiagnosticsProjectScope scope{"test-project", 7};
    ProjectDiagnosticsView view;
    view.scope = scope;
    view.project.name = "Diagnostics test";
    std::vector<DiagnosticsOperation> requests;
    std::string displayed;
    int reads = 0, debug_changes = 0;
    const auto provider = [&] { ++reads; return view; };
    const auto handler = [&](const DiagnosticsOperation& request) -> std::optional<std::string> {
        requests.push_back(request);
        view.status = request.kind == DiagnosticsOperationKind::CleanCache
            ? "Cache cleanup failed: test failure" : "Registry rebuild requested.";
        return view.status;
    };
    const auto debug = [&](const PhysicsDebugOptions& options) {
        ++debug_changes;
        view.physics_debug = options;
    };
    const auto frame = [&](bool collapsed = false) {
        acknowledge_textures();
        ImGui::NewFrame();
        if (panel.is_open()) {
            ImGui::SetNextWindowPos({0, 0});
            ImGui::SetNextWindowSize({1100, 950});
            ImGui::SetNextWindowCollapsed(collapsed);
        }
        ImGui::LogToBuffer();
        panel.draw(scope, provider, handler, debug);
        displayed = ImGui::GetCurrentContext()->LogBuffer.c_str();
        ImGui::LogFinish();
        ImGui::Render();
    };
    const auto activate = [&](const char* label, bool modal = false) {
        auto* window = ImGui::FindWindowByName(modal ? "Clean Project Cache?" : i18n::window("Project Diagnostics"));
        check(window != nullptr, "Expected panel/modal window missing");
        ImGui::ActivateItemByID(window->GetID(label));
    };

    frame();
    check(reads == 0, "Closed panel read detailed data");
    panel.set_open(true);
    frame(); frame(); frame();
    check(reads == 3, "Visible panel must obtain exactly one value snapshot per draw");
    const auto before_collapsed = reads;
    frame(true);
    check(reads == before_collapsed, "Collapsed panel performed Registry/Physics reads");
    frame(); frame();
    check(requests.empty() && debug_changes == 0, "Passive drawing executed an operation");

    activate("Rebuild Registry"); frame();
    check(requests.size() == 1 && requests.back().kind == DiagnosticsOperationKind::RebuildRegistry &&
        requests.back().scope == scope, "Rebuild did not emit one scoped intent");
    check(displayed.find("Registry rebuild requested.") != std::string::npos,
        "Rebuild feedback must appear during the same draw");
    activate("Scene View Physics Debug Draw"); frame();
    check(debug_changes == 1 && view.physics_debug.draw, "Debug checkbox did not use the existing state update port");

    activate("Clean Cache"); frame(); frame();
    check(requests.size() == 1, "Opening confirmation cleaned the cache");
    activate("Cancel", true); frame(); frame();
    check(requests.size() == 1, "Cancelling confirmation executed cleanup");
    activate("Clean Cache"); frame(); frame();
    activate("Clean", true); frame();
    check(displayed.find("Cache cleanup failed: test failure") != std::string::npos,
        "Cleanup failure must appear during the same draw");
    frame();
    check(requests.size() == 2 && requests.back().kind == DiagnosticsOperationKind::CleanCache,
        "Confirmed cleanup must emit exactly one intent");
    check(view.status == "Cache cleanup failed: test failure", "Cleanup failure feedback was lost");

    activate("Clean Cache"); frame(); frame();
    scope = {"other-project", 8}; view.scope = scope;
    panel.reset_project();
    check(panel.is_open(), "Project reset changed persisted window visibility");
    frame(); frame();
    check(requests.size() == 2, "Project reset submitted stale confirmation");
    activate("Clean Cache"); frame(); frame();
    scope.operation_token = 9; view.scope = scope;
    frame(); frame();
    check(requests.size() == 2, "Changed project generation submitted an old confirmation");
    view.scope = {"obsolete-project", 1};
    frame();
    check(requests.size() == 2 && debug_changes == 1, "Stale view modified state");
    view.scope = scope;
    view.registry = DiagnosticsRegistryInfo{true, true, 2, 3, 3, 0, {}, {}};
    view.physics = DiagnosticsPhysicsInfo{1, 1, 0, 0, 0, 0, 10, 0, 0.5};
    frame(); frame();
    check(ImGui::GetDrawData()->TotalVtxCount > 0, "Ready diagnostics produced no display data");
    const auto* english_window = ImGui::FindWindowByName(i18n::window("Project Diagnostics"));
    check(english_window != nullptr, "Diagnostics window identity is unavailable");
    const auto window_id = english_window->ID;
    const auto original_locale = i18n::locale();
    i18n::set_locale(i18n::Locale::ChineseSimplified);
    frame(); frame();
    check(ImGui::FindWindowByName(i18n::window("Project Diagnostics"))->ID == window_id,
        "Chinese title changed the persisted Dock/Session window identity");
    i18n::set_locale(i18n::Locale::English);
    frame(); frame();
    check(ImGui::FindWindowByName(i18n::window("Project Diagnostics"))->ID == window_id,
        "English title changed the persisted Dock/Session window identity");
    i18n::set_locale(original_locale);
    panel.set_open(false);
    const auto before_closed = reads;
    frame();
    check(reads == before_closed, "Closed panel continued querying data");
    ImGui::DestroyContext();
    return 0;
}
