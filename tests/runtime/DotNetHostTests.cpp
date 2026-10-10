#include "runtime/DotNetHost.h"
#include "runtime/CSharpScriptRuntime.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {

void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

nexus::runtime::RuntimeResourcePaths valid_context() {
    nexus::runtime::RuntimeResourcePaths context;
    context.installation_root = std::filesystem::path(
        NEXUS_TEST_EDITOR_EXECUTABLE).parent_path();
    context.dotnet_root = NEXUS_TEST_DOTNET_ROOT;
    context.hostfxr_path = NEXUS_TEST_HOSTFXR_PATH;
    context.managed_assemblies_root = NEXUS_TEST_MANAGED_ROOT;
    context.script_host_assembly =
        context.managed_assemblies_root / "Nexus.ScriptHost.dll";
    context.script_host_runtime_config =
        context.managed_assemblies_root /
        "Nexus.ScriptHost.runtimeconfig.json";
    return context;
}

} // namespace

int main(int argc, char** argv) {
    using namespace nexus::runtime;
    if (argc == 2 && std::string_view(argv[1]) == "--abi-mismatch") {
        DotNetHost host;
        const auto result = host.initialize(
            valid_context(), NEXUS_MANAGED_BRIDGE_ABI_VERSION + 1);
        require(result.error == DotNetHostError::VersionMismatch,
            "incompatible Managed ABI did not stop bridge loading");
        require(result.native_status ==
                NexusManagedBridgeStatus_AbiVersionMismatch,
            "incompatible Managed ABI returned the wrong structured status");
        require(!host.initialized(),
            "incompatible Managed ABI left DotNetHost initialized");
        std::cout << "DotNetHost ABI mismatch test passed\n";
        return 0;
    }
    const auto original_working_directory = std::filesystem::current_path();
    const auto temporary = std::filesystem::temp_directory_path() /
        std::filesystem::path(u8"Nexus DotNetHost 中文测试");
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
    require(host.bridge_abi_version() == NEXUS_MANAGED_BRIDGE_ABI_VERSION,
        "NativeManagedBridge version negotiation failed");
    const auto script_host = host.create_script_host();
    require(script_host != nullptr,
        "initialized DotNetHost did not expose the C# Script host adapter");
    const auto module_loaded = script_host->load_module(
        NEXUS_TEST_SCRIPT_ASSEMBLY, 77);
    require(module_loaded.success(), module_loaded.diagnostic.c_str());
    const auto module_unloaded = script_host->unload_module(77);
    require(module_unloaded.success && module_unloaded.load_context_collected,
        module_unloaded.diagnostic.c_str());
    const auto utf8 = host.probe_bridge_utf8("中文日志：Nexus ABI");
    require(utf8.success(), utf8.diagnostic.c_str());
    require(managed_log_level == NexusManagedLogLevel_Info &&
            managed_log_message == "中文日志：Nexus ABI",
        "Managed Debug log callback did not reach the native Console route");
    const auto converted_exception =
        host.probe_managed_exception_boundary();
    require(converted_exception.error == DotNetHostError::InternalError &&
            converted_exception.native_status ==
                NexusManagedBridgeStatus_ManagedException &&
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
        context, NEXUS_MANAGED_BRIDGE_ABI_VERSION + 1);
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
