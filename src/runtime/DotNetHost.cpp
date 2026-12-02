#include "DotNetHost.h"

#include "../core/Utf8Path.h"

#include <coreclr_delegates.h>
#include <hostfxr.h>
#include <nethost.h>

#include <filesystem>
#include <exception>
#include <iomanip>
#include <sstream>
#include <utility>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace sentwin::runtime {
namespace {

constexpr std::int32_t HostIncompatibleConfig =
    static_cast<std::int32_t>(0x800080A5u);
constexpr std::int32_t FrameworkMissingFailure =
    static_cast<std::int32_t>(0x80008096u);
using managed_entry_point_fn = int (SENTWIN_MANAGED_ABI_CALL*)();

DotNetHostResult failed(
    DotNetHostError error, std::string diagnostic,
    std::int32_t native_status = 0) {
    ScriptDiagnostic unified;
    unified.category =
        error == DotNetHostError::AssemblyMissing ||
        error == DotNetHostError::EntryPointMissing
        ? ScriptDiagnosticCategory::AssemblyLoadFailed
        : error == DotNetHostError::VersionMismatch
            ? ScriptDiagnosticCategory::ApiMisuse
            : ScriptDiagnosticCategory::RuntimeMissing;
    unified.summary = diagnostic;
    unified.detail = diagnostic;
    return {error, native_status, std::move(diagnostic), false,
        std::move(unified)};
}

std::string status_suffix(std::int32_t status) {
    std::ostringstream stream;
    stream << " (host status 0x" << std::hex << std::uppercase
           << static_cast<std::uint32_t>(status) << ')';
    return stream.str();
}

#ifdef _WIN32
std::string host_text_to_utf8(const wchar_t* value) {
    if (value == nullptr || *value == L'\0') return {};
    const int length = WideCharToMultiByte(
        CP_UTF8, 0, value, -1, nullptr, 0, nullptr, nullptr);
    if (length <= 1) return {};
    std::string result(static_cast<std::size_t>(length), '\0');
    WideCharToMultiByte(
        CP_UTF8, 0, value, -1, result.data(), length, nullptr, nullptr);
    result.resize(static_cast<std::size_t>(length - 1));
    return result;
}
#else
std::string host_text_to_utf8(const char* value) {
    return value == nullptr ? std::string{} : std::string(value);
}
#endif

thread_local std::string* host_error_sink = nullptr;

void HOSTFXR_CALLTYPE capture_host_error(const char_t* message) {
    if (host_error_sink == nullptr) return;
    if (!host_error_sink->empty()) host_error_sink->push_back('\n');
    host_error_sink->append(host_text_to_utf8(message));
}

class DynamicLibrary final {
public:
    DynamicLibrary() = default;
    ~DynamicLibrary() { reset(); }
    DynamicLibrary(const DynamicLibrary&) = delete;
    DynamicLibrary& operator=(const DynamicLibrary&) = delete;

    bool load(const std::filesystem::path& path) noexcept {
        reset();
#ifdef _WIN32
        handle_ = LoadLibraryExW(path.c_str(), nullptr,
            LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR |
            LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
#else
        handle_ = dlopen(path.c_str(), RTLD_LAZY | RTLD_LOCAL);
#endif
        return handle_ != nullptr;
    }

    template <typename T>
    T symbol(const char* name) const noexcept {
#ifdef _WIN32
        return reinterpret_cast<T>(GetProcAddress(handle_, name));
#else
        return reinterpret_cast<T>(dlsym(handle_, name));
#endif
    }

    void reset() noexcept {
        if (handle_ == nullptr) return;
#ifdef _WIN32
        FreeLibrary(handle_);
#else
        dlclose(handle_);
#endif
        handle_ = nullptr;
    }

private:
#ifdef _WIN32
    HMODULE handle_ = nullptr;
#else
    void* handle_ = nullptr;
#endif
};

std::filesystem::path resolve_hostfxr_with_nethost(
    const std::filesystem::path& dotnet_root, std::int32_t& status) {
    get_hostfxr_parameters parameters{};
    parameters.size = sizeof(parameters);
    parameters.dotnet_root = dotnet_root.c_str();

    std::size_t buffer_size = 0;
    status = get_hostfxr_path(nullptr, &buffer_size, &parameters);
    if (buffer_size == 0) return {};
    std::vector<char_t> buffer(buffer_size);
    status = get_hostfxr_path(buffer.data(), &buffer_size, &parameters);
    if (status != 0) return {};
    return std::filesystem::path(buffer.data()).lexically_normal();
}

bool same_file(
    const std::filesystem::path& left,
    const std::filesystem::path& right) noexcept {
    std::error_code error;
    const bool equivalent = std::filesystem::equivalent(left, right, error);
    return !error && equivalent;
}

} // namespace

struct DotNetHost::Impl {
    DynamicLibrary hostfxr_library;
    hostfxr_handle host_context = nullptr;
    hostfxr_close_fn close = nullptr;
    hostfxr_set_error_writer_fn set_error_writer = nullptr;
    load_assembly_and_get_function_pointer_fn load_assembly = nullptr;
    managed_entry_point_fn ping = nullptr;
    managed_entry_point_fn version = nullptr;
    NativeManagedBridge bridge;
    int ping_result = 0;
    int version_result = 0;
    std::filesystem::path dotnet_root;
    std::filesystem::path runtime_config;
    std::filesystem::path assembly;
    bool ready = false;

    void reset_host_state() noexcept {
        ready = false;
        bridge.shutdown();
        ping = nullptr;
        version = nullptr;
        load_assembly = nullptr;
        ping_result = 0;
        version_result = 0;
        if (host_context != nullptr && close != nullptr)
            close(host_context);
        host_context = nullptr;
        close = nullptr;
        set_error_writer = nullptr;
        hostfxr_library.reset();
        dotnet_root.clear();
        runtime_config.clear();
        assembly.clear();
    }

    ~Impl() { reset_host_state(); }
};

DotNetHost::DotNetHost() : impl_(std::make_unique<Impl>()) {}

DotNetHost::~DotNetHost() = default;

DotNetHostResult DotNetHost::initialize(
    const RuntimeResourcePaths& context,
    std::uint32_t requested_bridge_abi_version) {
    if (impl_->ready) {
        if (impl_->dotnet_root != context.dotnet_root ||
            impl_->runtime_config != context.script_host_runtime_config ||
            impl_->assembly != context.script_host_assembly ||
            impl_->bridge.abi_version() != requested_bridge_abi_version) {
            return failed(DotNetHostError::VersionMismatch,
                "CoreCLR is already initialized with a different host runtime or bridge ABI",
                SenTwinManagedBridgeStatus_AbiVersionMismatch);
        }
        return {DotNetHostError::None, 0,
            "CoreCLR is already initialized", true};
    }

    if (!context.dotnet_root.is_absolute() ||
        !std::filesystem::is_directory(context.dotnet_root))
        return failed(DotNetHostError::RuntimeMissing,
            "Host-specified .NET Runtime root is missing: " +
            sentwin::core::path_to_utf8(context.dotnet_root));
    if (!std::filesystem::is_directory(
            context.dotnet_root / "shared" / "Microsoft.NETCore.App"))
        return failed(DotNetHostError::RuntimeMissing,
            "Host-specified CoreCLR shared framework is missing: " +
            sentwin::core::path_to_utf8(context.dotnet_root));
    if (!context.hostfxr_path.is_absolute() ||
        !std::filesystem::is_regular_file(context.hostfxr_path))
        return failed(DotNetHostError::HostFxrMissing,
            "Host-specified hostfxr is missing: " +
            sentwin::core::path_to_utf8(context.hostfxr_path));
    if (!context.script_host_runtime_config.is_absolute() ||
        !std::filesystem::is_regular_file(context.script_host_runtime_config))
        return failed(DotNetHostError::RuntimeConfigInvalid,
            "Script Host runtimeconfig is missing: " +
            sentwin::core::path_to_utf8(context.script_host_runtime_config));
    if (!context.script_host_assembly.is_absolute() ||
        !std::filesystem::is_regular_file(context.script_host_assembly))
        return failed(DotNetHostError::AssemblyMissing,
            "Script Host assembly is missing: " +
            sentwin::core::path_to_utf8(context.script_host_assembly));

    std::int32_t resolve_status = 0;
    const auto resolved_hostfxr = resolve_hostfxr_with_nethost(
        context.dotnet_root, resolve_status);
    if (resolved_hostfxr.empty())
        return failed(DotNetHostError::HostFxrMissing,
            "nethost could not resolve hostfxr from the Host-specified Runtime" +
            status_suffix(resolve_status), resolve_status);
    if (!same_file(resolved_hostfxr, context.hostfxr_path))
        return failed(DotNetHostError::VersionMismatch,
            "nethost resolved a hostfxr outside the Host-selected hostfxr: " +
            sentwin::core::path_to_utf8(resolved_hostfxr));

    if (!impl_->hostfxr_library.load(context.hostfxr_path))
        return failed(DotNetHostError::HostFxrMissing,
            "Cannot load Host-specified hostfxr: " +
            sentwin::core::path_to_utf8(context.hostfxr_path));

    const auto initialize = impl_->hostfxr_library.symbol<
        hostfxr_initialize_for_runtime_config_fn>(
            "hostfxr_initialize_for_runtime_config");
    const auto get_delegate = impl_->hostfxr_library.symbol<
        hostfxr_get_runtime_delegate_fn>("hostfxr_get_runtime_delegate");
    impl_->close = impl_->hostfxr_library.symbol<hostfxr_close_fn>(
        "hostfxr_close");
    impl_->set_error_writer = impl_->hostfxr_library.symbol<
        hostfxr_set_error_writer_fn>("hostfxr_set_error_writer");
    if (initialize == nullptr || get_delegate == nullptr ||
        impl_->close == nullptr) {
        impl_->reset_host_state();
        return failed(DotNetHostError::InternalError,
            "Host-specified hostfxr is missing required Hosting API exports");
    }

    std::string host_diagnostic;
    hostfxr_error_writer_fn previous_writer = nullptr;
    if (impl_->set_error_writer != nullptr) {
        host_error_sink = &host_diagnostic;
        previous_writer = impl_->set_error_writer(capture_host_error);
    }

    // The exact hostfxr binary was selected and loaded above. With null
    // parameters hostfxr derives dotnet_root from that fixed library location,
    // rather than consulting PATH, DOTNET_ROOT, or another installation.
    const std::int32_t initialize_status = initialize(
        context.script_host_runtime_config.c_str(), nullptr,
        &impl_->host_context);

    if (impl_->set_error_writer != nullptr) {
        impl_->set_error_writer(previous_writer);
        host_error_sink = nullptr;
    }
    if (initialize_status < 0 || impl_->host_context == nullptr) {
        const DotNetHostError error =
            initialize_status == HostIncompatibleConfig ||
            initialize_status == FrameworkMissingFailure
            ? DotNetHostError::VersionMismatch
            : DotNetHostError::RuntimeConfigInvalid;
        if (host_diagnostic.empty())
            host_diagnostic = "hostfxr rejected Script Host runtimeconfig";
        host_diagnostic += status_suffix(initialize_status);
        impl_->reset_host_state();
        return failed(error, std::move(host_diagnostic), initialize_status);
    }

    void* load_assembly = nullptr;
    const std::int32_t delegate_status = get_delegate(
        impl_->host_context,
        hdt_load_assembly_and_get_function_pointer,
        &load_assembly);
    if (delegate_status < 0 || load_assembly == nullptr) {
        impl_->reset_host_state();
        return failed(DotNetHostError::InternalError,
            "Cannot acquire load_assembly_and_get_function_pointer" +
            status_suffix(delegate_status), delegate_status);
    }
    impl_->load_assembly = reinterpret_cast<
        load_assembly_and_get_function_pointer_fn>(load_assembly);

    constexpr const char_t* type_name =
#ifdef _WIN32
        L"SenTwin.ScriptHost.NativeEntryPoints, SenTwin.ScriptHost";
#else
        "SenTwin.ScriptHost.NativeEntryPoints, SenTwin.ScriptHost";
#endif
    void* ping = nullptr;
    const std::int32_t ping_status = impl_->load_assembly(
        context.script_host_assembly.c_str(), type_name,
#ifdef _WIN32
        L"Ping",
#else
        "Ping",
#endif
        UNMANAGEDCALLERSONLY_METHOD, nullptr, &ping);
    void* version = nullptr;
    const std::int32_t version_status = impl_->load_assembly(
        context.script_host_assembly.c_str(), type_name,
#ifdef _WIN32
        L"Version",
#else
        "Version",
#endif
        UNMANAGEDCALLERSONLY_METHOD, nullptr, &version);
    void* initialize_bridge = nullptr;
    const std::int32_t bridge_entry_status = impl_->load_assembly(
        context.script_host_assembly.c_str(), type_name,
#ifdef _WIN32
        L"InitializeBridge",
#else
        "InitializeBridge",
#endif
        UNMANAGEDCALLERSONLY_METHOD, nullptr, &initialize_bridge);
    if (ping_status != 0 || version_status != 0 ||
        bridge_entry_status != 0 || ping == nullptr || version == nullptr ||
        initialize_bridge == nullptr) {
        const std::int32_t status = ping_status != 0
            ? ping_status : (version_status != 0
                ? version_status : bridge_entry_status);
        impl_->reset_host_state();
        return failed(DotNetHostError::EntryPointMissing,
            "SenTwin.ScriptHost Ping, Version, or InitializeBridge entry point is missing" +
            status_suffix(status), status);
    }

    impl_->ping = reinterpret_cast<managed_entry_point_fn>(ping);
    impl_->version = reinterpret_cast<managed_entry_point_fn>(version);
    impl_->ping_result = impl_->ping();
    impl_->version_result = impl_->version();
    if (impl_->version_result != ExpectedHostAbiVersion) {
        impl_->reset_host_state();
        return failed(DotNetHostError::VersionMismatch,
            "SenTwin.ScriptHost ABI version does not match the native Editor");
    }
    if (impl_->ping_result != ExpectedPingValue) {
        impl_->reset_host_state();
        return failed(DotNetHostError::InternalError,
            "SenTwin.ScriptHost Ping returned an unexpected value");
    }

    const auto bridge_result = impl_->bridge.initialize(
        reinterpret_cast<SenTwinManagedBridgeInitializeFn>(initialize_bridge),
        requested_bridge_abi_version);
    if (!bridge_result.success()) {
        const auto error = bridge_result.status ==
            SenTwinManagedBridgeStatus_AbiVersionMismatch
            ? DotNetHostError::VersionMismatch
            : DotNetHostError::InternalError;
        const auto status = bridge_result.status;
        const auto diagnostic = bridge_result.diagnostic;
        impl_->reset_host_state();
        return failed(error, diagnostic, status);
    }

    impl_->dotnet_root = context.dotnet_root;
    impl_->runtime_config = context.script_host_runtime_config;
    impl_->assembly = context.script_host_assembly;
    impl_->ready = true;
    return {};
}

DotNetHostResult DotNetHost::shutdown(
    const std::function<void()>& release_script_state) noexcept {
    std::string diagnostic;
    try {
        if (release_script_state) release_script_state();
    } catch (const std::exception& error) {
        diagnostic = "Script state release failed: ";
        diagnostic += error.what();
    } catch (...) {
        diagnostic = "Script state release failed with an unknown error";
    }
    impl_->reset_host_state();
    if (!diagnostic.empty())
        return failed(DotNetHostError::InternalError, std::move(diagnostic));
    return {};
}

bool DotNetHost::initialized() const noexcept { return impl_->ready; }
int DotNetHost::managed_host_version() const noexcept {
    return impl_->version_result;
}
int DotNetHost::ping_value() const noexcept { return impl_->ping_result; }
std::uint32_t DotNetHost::bridge_abi_version() const noexcept {
    return impl_->bridge.abi_version();
}

std::shared_ptr<ICSharpScriptHost> DotNetHost::create_script_host() {
    return impl_->ready ? impl_->bridge.create_script_host() : nullptr;
}

DotNetHostResult DotNetHost::probe_bridge_utf8(
    std::string_view value) noexcept {
    const auto result = impl_->bridge.probe_utf8(value);
    if (result.success()) return {};
    return failed(DotNetHostError::InternalError,
        result.diagnostic, result.status);
}

DotNetHostResult DotNetHost::probe_managed_exception_boundary() noexcept {
    const auto result = impl_->bridge.probe_exception();
    if (result.success()) return {};
    return failed(DotNetHostError::InternalError,
        result.diagnostic, result.status);
}

const char* dotnet_host_error_name(DotNetHostError error) noexcept {
    switch (error) {
    case DotNetHostError::None: return "None";
    case DotNetHostError::RuntimeMissing: return "RuntimeMissing";
    case DotNetHostError::HostFxrMissing: return "HostFxrMissing";
    case DotNetHostError::RuntimeConfigInvalid: return "RuntimeConfigInvalid";
    case DotNetHostError::AssemblyMissing: return "AssemblyMissing";
    case DotNetHostError::EntryPointMissing: return "EntryPointMissing";
    case DotNetHostError::VersionMismatch: return "VersionMismatch";
    case DotNetHostError::InternalError: return "InternalError";
    }
    return "InternalError";
}

} // namespace sentwin::runtime
