#include "runtime/RuntimeServiceLifecycle.h"
#include "runtime/RuntimeBehaviorWorld.h"
#include "runtime/CSharpScriptRuntime.h"
#include "runtime/DotNetHost.h"
#include "runtime/ui/RuntimeFont.h"
#include "runtime/ui/RuntimeUiTypes.h"
#include "physics/PhysicsWorld.h"
#include "input/InputRouter.h"

#include <fstream>
#include <iostream>
#include <regex>
#include <set>
#include <stdexcept>

using namespace sentwin::runtime;
namespace {
void require(bool condition, const char* message) { if (!condition) throw std::runtime_error(message); }
// Test-only adapter. Production deliberately ships no pretend Player adapter.
class Probe final : public IRuntimeService {
public:
    Probe(RuntimeServiceKind kind, std::vector<int>& events, int failure, bool throws, bool stop_failure)
        : kind_(kind), events_(events), failure_(failure), throws_(throws), stop_failure_(stop_failure) {}
    RuntimeServiceKind kind() const noexcept override { return kind_; }
    RuntimeServiceResult start(const RuntimeInitializationContext& context) override {
        require(context.session.valid_for_play(), "Adapter received no runtime scope");
        events_.push_back(static_cast<int>(kind_) + 1);
        if (static_cast<int>(kind_) == failure_) {
            if (throws_) throw std::runtime_error("Probe startup exception");
            return {RuntimeServiceStatus::InitializationFailed, kind_, "Probe startup failed"};
        }
        return {};
    }
    RuntimeServiceResult stop() noexcept override {
        events_.push_back(-static_cast<int>(kind_) - 1);
        if (stop_failure_) return {RuntimeServiceStatus::ShutdownFailed, kind_, "Probe stop failed"};
        return {};
    }
private:
    RuntimeServiceKind kind_;
    std::vector<int>& events_;
    int failure_;
    bool throws_, stop_failure_;
};
std::vector<std::unique_ptr<IRuntimeService>> probes(std::vector<int>& events, int failure = -1,
    bool throws = false, bool stop_failure = false) {
    std::vector<std::unique_ptr<IRuntimeService>> result;
    for (auto kind : RuntimeStartupOrder) result.push_back(std::make_unique<Probe>(kind, events, failure, throws, stop_failure));
    return result;
}
void include_boundary(const std::filesystem::path& file, std::set<std::filesystem::path>& visited) {
    const auto canonical = std::filesystem::weakly_canonical(file);
    if (!visited.insert(canonical).second) return;
    std::ifstream stream(canonical);
    require(static_cast<bool>(stream), "Cannot inspect runtime dependency file");
    const std::regex quoted_include(R"regex(^\s*#\s*include\s*"([^"]+)")regex");
    std::string line;
    while (std::getline(stream, line)) {
        std::smatch match;
        if (!std::regex_search(line, match, quoted_include)) continue;
        const auto include = match[1].str();
        auto candidate = canonical.parent_path() / include;
        if (!std::filesystem::exists(candidate)) candidate = std::filesystem::path(SENTWIN_SOURCE_ROOT) / "src" / include;
        if (!std::filesystem::exists(candidate)) continue; // Third-party/generated header.
        const auto relative = std::filesystem::weakly_canonical(candidate).lexically_relative(std::filesystem::path(SENTWIN_SOURCE_ROOT) / "src").generic_string();
        if (relative.starts_with("editor/") || relative.starts_with("hub/") ||
            relative == "core/EditorRuntimeContext.h" || relative.find("ImGui") != std::string::npos)
            throw std::runtime_error("Runtime dependency crosses Editor boundary: " + relative);
        include_boundary(candidate, visited);
    }
}
}
int main() {
    try {
        RuntimeInitializationContext context;
        context.project = sentwin::core::ProjectContext::legacy_development(
            std::filesystem::temp_directory_path() / "RuntimeBoundary", "Boundary", "project-1");
        context.resources.installation_root = context.project.project_root / "Runtime";
        context.resources.shader_root = context.resources.installation_root / "Shaders";
        context.session = {SceneIdentity{"scene-1"}, RuntimeEpoch{1}, PlaySessionGeneration{1}};
        std::vector<int> events; events.reserve(64);
        {
            RuntimeServiceLifecycle lifecycle(probes(events));
            require(lifecycle.start(context).success() && lifecycle.running(), "Complete runtime startup failed");
            require(events == std::vector<int>({1,2,3,4,5,6,7,8}), "Wrong startup order");
            require(lifecycle.start(context).status == RuntimeServiceStatus::AlreadyRunning, "Repeated startup was accepted");
            require(lifecycle.stop().success() && !lifecycle.running(), "Shutdown failed");
            const auto expected = std::vector<int>{1,2,3,4,5,6,7,8,-8,-7,-6,-5,-4,-3,-2,-1};
            require(events == expected, "GPU/window/Scene release order is wrong");
            require(lifecycle.stop().success() && events == expected, "Repeated stop released services twice");
        }
        for (bool throws : {false, true}) {
            events.clear();
            RuntimeServiceLifecycle lifecycle(probes(events, 5, throws));
            require(!lifecycle.start(context).success() && !lifecycle.running(), "Failed startup became running");
            require(events == std::vector<int>({1,2,3,4,5,6,-6,-5,-4,-3,-2,-1}), "Failed startup leaked partial services");
        }
        events.clear();
        auto wrong = probes(events); std::swap(wrong[2], wrong[3]);
        RuntimeServiceLifecycle incorrect(std::move(wrong));
        require(incorrect.start(context).status == RuntimeServiceStatus::InvalidOrder && events.empty(), "Bad order caused initialization side effects");
        auto invalid = context; invalid.session.runtime_epoch = {};
        RuntimeServiceLifecycle missing_scope(probes(events));
        require(missing_scope.start(invalid).status == RuntimeServiceStatus::InvalidContext && events.empty(), "Invalid session started services");
        RuntimeServiceLifecycle missing_adapter({});
        require(missing_adapter.start(context).status == RuntimeServiceStatus::InvalidOrder && events.empty(), "Missing adapter triggered a fake runtime fallback");
        RuntimeServiceLifecycle failing_stop(probes(events, -1, false, true));
        require(failing_stop.start(context).success() && !failing_stop.stop().success() && failing_stop.shutdown_errors().size() == 8,
            "Shutdown error prevented dependent cleanup");

        ScriptCompilationSnapshot assembly;
        assembly.project_uuid = "project-1"; assembly.compile_generation = 7; assembly.available = true;
        PublishedScriptAssemblyCatalog catalog(assembly);
        assembly.project_uuid = "other-project";
        require(catalog.script_compilation_snapshot().project_uuid == "project-1", "Player catalog borrowed Editor compile state");

        sentwin::input::InputDeviceState input;
        input.begin_frame(); input.set_window_focused(true);
        input.set_key(sentwin::input::SenTwinKey::LeftControl, true);
        input.set_key(sentwin::input::SenTwinKey::S, true);
        sentwin::input::PlayerInputRoutingContext routing;
        routing.viewport_size_valid = true; routing.runtime_active = true; routing.session_generation = 1;
        routing.pointer_position_pixels = {120, 240};
        sentwin::input::InputRouter router;
        const auto& routed = router.route_player_frame(input, routing);
        require(routed.runtime_allowed && !routed.editor_shortcuts_allowed && !routed.scene_camera_allowed &&
            routed.runtime.key_down(sentwin::input::SenTwinKey::S) && routed.runtime.mouse_game_view_position().x == 120,
            "Player input needs Editor/ImGui or discards valid gameplay Control chords");
        routing.paused = true;
        require(!router.route_player_frame(input, routing).runtime_allowed, "Player pause forwarded gameplay input");
        routing.stepping = true;
        (void)router.route_player_frame(input, routing);
        require(router.consume_runtime_frame(1).has_value() && !router.consume_runtime_frame(1).has_value(), "Player Step consumed input twice");
        router.invalidate_runtime(sentwin::input::RuntimeInputInvalidationReason::Stop);
        require(!router.consume_runtime_frame(1).has_value(), "Stopped Player reused old input");
        routing.session_generation = 0;
        require(!router.route_player_frame(input, routing).runtime_allowed, "Player input accepted an invalid session");

        std::set<std::filesystem::path> visited;
        for (const auto* file : {"runtime/RuntimeServiceLifecycle.h", "runtime/RuntimeBehaviorWorld.h",
                "runtime/CSharpScriptRuntime.h", "runtime/DotNetHost.h", "runtime/ui/RuntimeFont.h",
                "runtime/ui/RuntimeUiTypes.h", "runtime/SceneRuntimeMutation.h", "physics/PhysicsWorld.h", "input/InputRouter.h",
                "assets/AssetManager.h"})
            include_boundary(std::filesystem::path(SENTWIN_SOURCE_ROOT) / "src" / file, visited);
        std::cout << "Runtime service order and dependency boundaries passed; headers checked=" << visited.size() << '\n';
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
