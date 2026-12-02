#include "runtime/DotNetHost.h"
#include "runtime/CSharpScriptRuntime.h"
#include <glm/gtc/matrix_transform.hpp>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {

void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

sentwin::runtime::RuntimeResourcePaths valid_context() {
    sentwin::runtime::RuntimeResourcePaths context;
    context.installation_root = std::filesystem::path(
        SENTWIN_TEST_EDITOR_EXECUTABLE).parent_path();
    context.dotnet_root = SENTWIN_TEST_DOTNET_ROOT;
    context.hostfxr_path = SENTWIN_TEST_HOSTFXR_PATH;
    context.managed_assemblies_root = SENTWIN_TEST_MANAGED_ROOT;
    context.script_host_assembly =
        context.managed_assemblies_root / "SenTwin.ScriptHost.dll";
    context.script_host_runtime_config =
        context.managed_assemblies_root /
        "SenTwin.ScriptHost.runtimeconfig.json";
    return context;
}

} // namespace

int main(int argc, char** argv) {
    using namespace sentwin::runtime;
    if (argc == 2 && std::string_view(argv[1]) == "--abi-mismatch") {
        DotNetHost host;
        const auto result = host.initialize(
            valid_context(), SENTWIN_MANAGED_BRIDGE_ABI_VERSION - 1);
        require(result.error == DotNetHostError::VersionMismatch,
            "incompatible Managed ABI did not stop bridge loading");
        require(result.native_status ==
                SenTwinManagedBridgeStatus_AbiVersionMismatch,
            "incompatible Managed ABI returned the wrong structured status");
        require(!host.initialized(),
            "incompatible Managed ABI left DotNetHost initialized");
        std::cout << "DotNetHost ABI mismatch test passed\n";
        return 0;
    }
    const auto original_working_directory = std::filesystem::current_path();
    const auto temporary = std::filesystem::temp_directory_path() /
        std::filesystem::path(u8"SenTwin DotNetHost 中文测试");
    std::filesystem::remove_all(temporary);
    std::filesystem::create_directories(temporary / u8"任意工作目录");

    std::cout << "[DotNetHost] missing Runtime\n" << std::flush;
    {
        DotNetHost host;
        auto missing = valid_context();
        missing.dotnet_root = temporary / "MissingRuntime";
        const auto result = host.initialize(missing);
        require(result.error == DotNetHostError::RuntimeMissing,
            "missing Runtime did not return RuntimeMissing");
        require(result.script_diagnostic &&
                result.script_diagnostic->category ==
                    ScriptDiagnosticCategory::RuntimeMissing,
            "missing Runtime did not produce unified ScriptDiagnostic");
        require(!host.initialized(),
            "failed Runtime initialization changed host state");
    }

    std::cout << "[DotNetHost] normal startup\n" << std::flush;
    std::string managed_log_message;
    std::uint32_t managed_log_level = 0;
    set_native_managed_log_handler(
        [&](std::uint32_t level, std::string_view message) {
            managed_log_level = level;
            managed_log_message.assign(message);
        });
    std::filesystem::current_path(temporary / u8"任意工作目录");
    DotNetHost host;
    const auto context = valid_context();
    const auto initialized = host.initialize(context);
    require(initialized.success() && host.initialized(),
        initialized.diagnostic.c_str());
    require(host.ping_value() == DotNetHost::ExpectedPingValue,
        "managed Ping entry point failed");
    require(host.managed_host_version() == DotNetHost::ExpectedHostAbiVersion,
        "managed Version entry point failed");
    require(host.bridge_abi_version() == SENTWIN_MANAGED_BRIDGE_ABI_VERSION,
        "NativeManagedBridge version negotiation failed");
    const auto script_host = host.create_script_host();
    require(script_host != nullptr,
        "initialized DotNetHost did not expose the C# Script host adapter");
    const auto module_loaded = script_host->load_module(
        SENTWIN_TEST_SCRIPT_ASSEMBLY, 77);
    require(module_loaded.success(), module_loaded.diagnostic.c_str());
    struct Mutation : IRuntimeMutation { RuntimeBehaviorResult apply(const RuntimeMutationRequest&) override {return {};}} mutation;
    struct CameraProvider : IRuntimeCameraQuery {
        sentwin::math::QueryStatus state=sentwin::math::QueryStatus::Success;
        sentwin::math::QueryResult<RuntimeCameraFrame> read(const CameraQueryScope& scope,const RuntimeCameraIdentity* expected) const override {
            using namespace sentwin::math;
            if(state!=QueryStatus::Success)return QueryResult<RuntimeCameraFrame>::failed(state);
            if(scope.project_uuid!="camera-project" || scope.scene.value!="camera-scene" || scope.play.value()!=31 || scope.epoch.value()!=7 ||
                (expected && (expected->scene_lifetime!=123 || expected->object.value()!="camera-stable-id" || expected->play!=31 || expected->epoch!=7)))
                return QueryResult<RuntimeCameraFrame>::failed(QueryStatus::ScopeExpired);
            auto p=glm::perspective(glm::radians(90.f),2.f,1.f,11.f);p[1][1]*=-1;
            const glm::mat4 view(1);
            const auto projection=prepare_camera_projection({view,p});
            if(!projection)return QueryResult<RuntimeCameraFrame>::failed(projection.status);
            return QueryResult<RuntimeCameraFrame>::ok({{GameObjectId::from_string("camera-stable-id"),123,31,7},*projection.value,{1920,960}});
        }
    } camera;
    RuntimeBehaviorContext invocation{"camera-project",{"camera-scene"},PlaySessionGeneration{31},RuntimeEpoch{7},
        GameObjectId::from_string("caller"),0,0,{},&mutation};
    invocation.camera_query=&camera;
    auto input=std::make_shared<InputActionSnapshot>(); input->project_uuid=invocation.project_uuid;
    input->play_session_generation=31;input->input_generation=1;input->action_asset_generation=1;input->frame_sequence=1;
    input->pointer_screen_valid=true;input->pointer_screen_position={960,480};input->pointer_screen_extent={1920,960};invocation.input=input;
    sentwin::scene::ScriptComponent component;
    const auto instance=script_host->create_instance("tests.coordinate-native",component,invocation,77);
    require(instance.success(),instance.diagnostic.c_str());
    auto call=script_host->invoke(instance.handle,ScriptLifecycleCallback::Update,invocation);
    require(call.success(),call.diagnostic.c_str());
    camera.state=sentwin::math::QueryStatus::CameraMissing;
    call=script_host->invoke(instance.handle,ScriptLifecycleCallback::Update,invocation);require(call.success(),call.diagnostic.c_str());
    camera.state=sentwin::math::QueryStatus::ScopeExpired;
    call=script_host->invoke(instance.handle,ScriptLifecycleCallback::Update,invocation);require(call.success(),call.diagnostic.c_str());
    invocation.camera_query=nullptr;
    call=script_host->invoke(instance.handle,ScriptLifecycleCallback::Update,invocation);require(call.success(),call.diagnostic.c_str());
    script_host->release_instance(instance.handle);
    // A host without the Player capability must never touch an Editor authoring Scene.
    const auto unsupported = script_host->create_instance("tests.scene-switch-unsupported",component,invocation,77);
    require(unsupported.success(),unsupported.diagnostic.c_str());
    call=script_host->invoke(unsupported.handle,ScriptLifecycleCallback::Update,invocation);
    script_host->release_instance(unsupported.handle);
    if (!call.success()) {
        std::cerr << call.diagnostic << '\n';
        return 1; // Keep CTest failures non-interactive on the Win32 Debug CRT.
    }
    const auto module_unloaded = script_host->unload_module(77);
    require(module_unloaded.success && module_unloaded.load_context_collected,
        module_unloaded.diagnostic.c_str());
    const auto utf8 = host.probe_bridge_utf8("中文日志：SenTwin ABI");
    require(utf8.success(), utf8.diagnostic.c_str());
    require(managed_log_level == SenTwinManagedLogLevel_Info &&
            managed_log_message == "中文日志：SenTwin ABI",
        "Managed Debug log callback did not reach the native Console route");
    const auto converted_exception =
        host.probe_managed_exception_boundary();
    require(converted_exception.error == DotNetHostError::InternalError &&
            converted_exception.native_status ==
                SenTwinManagedBridgeStatus_ManagedException &&
            converted_exception.diagnostic.find("Managed boundary probe") !=
                std::string::npos,
        "Managed exception was not converted to a structured ABI error");
    require(std::filesystem::current_path() ==
            temporary / u8"任意工作目录",
        "DotNetHost changed Current Working Directory");

    std::cout << "[DotNetHost] repeated initialization\n" << std::flush;
    const auto repeated = host.initialize(context);
    require(repeated.success() && repeated.already_initialized,
        "repeated initialization was not an idempotent success");
    const auto incompatible_repeated = host.initialize(
        context, SENTWIN_MANAGED_BRIDGE_ABI_VERSION + 1);
    require(incompatible_repeated.error == DotNetHostError::VersionMismatch &&
            host.initialized(),
        "repeated initialization accepted an incompatible bridge ABI");

    std::cout << "[DotNetHost] safe shutdown\n" << std::flush;
    bool released_before_host = false;
    const auto shutdown = host.shutdown([&] {
        released_before_host = host.initialized();
    });
    require(shutdown.success() && released_before_host && !host.initialized(),
        "safe shutdown did not release script state before Host state");
    require(host.shutdown().success(), "repeated shutdown must be safe");
    set_native_managed_log_handler({});

    std::cout << "[DotNetHost] invalid runtimeconfig\n" << std::flush;
    {
        DotNetHost invalid_host;
        auto invalid = valid_context();
        invalid.script_host_runtime_config = temporary / "invalid.runtimeconfig.json";
        std::ofstream(invalid.script_host_runtime_config) << "{ invalid json";
        const auto result = invalid_host.initialize(invalid);
        require(result.error == DotNetHostError::RuntimeConfigInvalid,
            "invalid runtimeconfig did not return RuntimeConfigInvalid");
        require(!invalid_host.initialized(),
            "invalid runtimeconfig changed host state");
    }

    std::filesystem::current_path(original_working_directory);
    std::filesystem::remove_all(temporary);
    std::cout << "DotNetHost tests passed\n";
    return 0;
}
