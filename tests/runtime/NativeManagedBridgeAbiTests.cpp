#include "runtime/NativeManagedBridge.h"

#include <cstddef>
#include <iostream>
#include <stdexcept>
#include <type_traits>

namespace {

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

} // namespace

int main() {
    require(nexus::runtime::native_managed_bridge_layout_is_valid(),
        "NativeManagedBridge layout validation failed");
    require(std::is_standard_layout_v<NexusUtf8StringView> &&
            std::is_trivially_copyable_v<NexusUtf8StringView>,
        "UTF-8 view is not POD-compatible");
    require(std::is_standard_layout_v<NexusNativeHandle> &&
            std::is_trivially_copyable_v<NexusNativeHandle>,
        "native Handle + Generation is not POD-compatible");
    require(offsetof(NexusUtf8StringView, Data) == 8,
        "UTF-8 view Data offset changed");
    require(offsetof(NexusNativeHandle, Value) == 8 &&
            offsetof(NexusNativeHandle, Generation) == 16,
        "native Handle + Generation offsets changed");
    require(sizeof(NexusManagedBridgeError) == 528,
        "structured ABI error layout changed");
    require(offsetof(NexusNativeCallbackTable, BridgeHandle) == 8,
        "native callback table header layout changed");
    require(offsetof(NexusManagedExportTable, ProbeUtf8) == 8,
        "Managed export table header layout changed");
    require(std::is_standard_layout_v<NexusInputActionStateSnapshot> &&
            std::is_trivially_copyable_v<NexusInputActionStateSnapshot>,
        "input action state is not POD-compatible");
    require(sizeof(NexusInputActionStateSnapshot) == 32 &&
            offsetof(NexusInputActionStateSnapshot, ActionUuidHash) == 8 &&
            offsetof(NexusInputActionStateSnapshot, ActionNameHash) == 16,
        "input action state ABI layout changed");
    require(sizeof(NexusInputActionSnapshotView) == 72 &&
            offsetof(NexusInputActionSnapshotView, States) == 48 &&
            offsetof(NexusInputActionSnapshotView, StateCount) == 56,
        "input action snapshot view ABI layout changed");
    require(sizeof(NexusManagedRigidbodySnapshot) == 56 &&
            sizeof(NexusManagedPhysicsCommand) == 48 &&
            sizeof(NexusManagedRaycastQuery) == 56 &&
            sizeof(NexusManagedRaycastHit) == 88 &&
            sizeof(NexusManagedContactSnapshot) == 120,
        "Physics ABI value layout changed");
    require(std::is_trivially_copyable_v<NexusManagedContactSnapshot> &&
            std::is_trivially_copyable_v<NexusManagedRaycastHit>,
        "Physics ABI values contain unsafe ownership");
    require(std::is_trivially_copyable_v<NexusManagedUiClickSnapshot> &&
            sizeof(NexusManagedUiClickSnapshot) == 40,
        "UI click ABI snapshot layout changed");
    require(NEXUS_MANAGED_BRIDGE_ABI_VERSION == 5,
        "NativeManagedBridge ABI version changed unexpectedly");
    std::cout << "NativeManagedBridge ABI layout tests passed\n";
    return 0;
}
