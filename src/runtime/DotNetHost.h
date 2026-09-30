#pragma once

#include "../core/EditorRuntimeContext.h"
#include "NativeManagedBridge.h"
#include "ScriptDiagnostic.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace nexus::runtime {

class ICSharpScriptHost;

enum class DotNetHostError : std::uint8_t {
    None,
    RuntimeMissing,
    HostFxrMissing,
    RuntimeConfigInvalid,
    AssemblyMissing,
    EntryPointMissing,
    VersionMismatch,
    InternalError,
};

struct DotNetHostResult {
    DotNetHostError error = DotNetHostError::None;
    std::int32_t native_status = 0;
    std::string diagnostic;
    bool already_initialized = false;
    std::optional<ScriptDiagnostic> script_diagnostic;

    bool success() const noexcept { return error == DotNetHostError::None; }
};

class DotNetHost final {
public:
    static constexpr int ExpectedHostAbiVersion =
        NEXUS_MANAGED_BRIDGE_ABI_VERSION;
    static constexpr int ExpectedPingValue = 0x4E585348;

    DotNetHost();
    ~DotNetHost();
    DotNetHost(const DotNetHost&) = delete;
    DotNetHost& operator=(const DotNetHost&) = delete;
    DotNetHost(DotNetHost&&) = delete;
    DotNetHost& operator=(DotNetHost&&) = delete;

    DotNetHostResult initialize(
        const nexus::core::EditorRuntimeContext& context,
        std::uint32_t requested_bridge_abi_version =
            NEXUS_MANAGED_BRIDGE_ABI_VERSION);

    // release_script_state runs before entry points, Host Context, and hostfxr
    // library state are released. It is the shutdown seam for future modules.
    DotNetHostResult shutdown(
        const std::function<void()>& release_script_state = {}) noexcept;

    bool initialized() const noexcept;
    int managed_host_version() const noexcept;
    int ping_value() const noexcept;
    std::uint32_t bridge_abi_version() const noexcept;
    DotNetHostResult probe_bridge_utf8(std::string_view value) noexcept;
    DotNetHostResult probe_managed_exception_boundary() noexcept;
    std::shared_ptr<ICSharpScriptHost> create_script_host();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

const char* dotnet_host_error_name(DotNetHostError error) noexcept;

} // namespace nexus::runtime
