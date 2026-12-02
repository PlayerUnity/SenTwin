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
    require(sentwin::runtime::native_managed_bridge_layout_is_valid(),
        "NativeManagedBridge layout validation failed");
    require(std::is_standard_layout_v<SenTwinUtf8StringView> &&
            std::is_trivially_copyable_v<SenTwinUtf8StringView>,
        "UTF-8 view is not POD-compatible");
    require(std::is_standard_layout_v<SenTwinNativeHandle> &&
            std::is_trivially_copyable_v<SenTwinNativeHandle>,
        "native Handle + Generation is not POD-compatible");
    require(offsetof(SenTwinUtf8StringView, Data) == 8,
        "UTF-8 view Data offset changed");
    require(offsetof(SenTwinNativeHandle, Value) == 8 &&
            offsetof(SenTwinNativeHandle, Generation) == 16,
        "native Handle + Generation offsets changed");
    require(sizeof(SenTwinManagedBridgeError) == 528,
        "structured ABI error layout changed");
    require(offsetof(SenTwinNativeCallbackTable, BridgeHandle) == 8,
        "native callback table header layout changed");
    require(offsetof(SenTwinManagedExportTable, ProbeUtf8) == 8,
        "Managed export table header layout changed");
    require(std::is_standard_layout_v<SenTwinInputActionStateSnapshot> &&
            std::is_trivially_copyable_v<SenTwinInputActionStateSnapshot>,
        "input action state is not POD-compatible");
    require(sizeof(SenTwinInputActionStateSnapshot) == 32 &&
            offsetof(SenTwinInputActionStateSnapshot, ActionUuidHash) == 8 &&
            offsetof(SenTwinInputActionStateSnapshot, ActionNameHash) == 16,
        "input action state ABI layout changed");
    require(sizeof(SenTwinInputActionSnapshotView) == 72 &&
            offsetof(SenTwinInputActionSnapshotView, States) == 48 &&
            offsetof(SenTwinInputActionSnapshotView, StateCount) == 56,
        "input action snapshot view ABI layout changed");
    require(sizeof(SenTwinManagedRigidbodySnapshot) == 56 &&
            sizeof(SenTwinManagedPhysicsCommand) == 48 &&
            sizeof(SenTwinManagedRaycastQuery) == 56 &&
            sizeof(SenTwinManagedRaycastHit) == 88 &&
            sizeof(SenTwinManagedContactSnapshot) == 120,
        "Physics ABI value layout changed");
    require(std::is_trivially_copyable_v<SenTwinManagedContactSnapshot> &&
            std::is_trivially_copyable_v<SenTwinManagedRaycastHit>,
        "Physics ABI values contain unsafe ownership");
    require(std::is_trivially_copyable_v<SenTwinManagedUiClickSnapshot> &&
            sizeof(SenTwinManagedUiClickSnapshot) == 40,
        "UI click ABI snapshot layout changed");
    require(SENTWIN_MANAGED_BRIDGE_ABI_VERSION == 9 && sizeof(SenTwinNativeCallbackTable)==128 &&
        offsetof(SenTwinNativeCallbackTable,ReadInputField)==96,
        "NativeManagedBridge ABI version changed unexpectedly");
    require(sizeof(SenTwinSceneSwitchRequest)==48 && sizeof(SenTwinSceneSwitchResponse)==832 &&
        offsetof(SenTwinSceneSwitchResponse,TargetUuid)==64 && offsetof(SenTwinNativeCallbackTable,SceneSwitch)==120 &&
        std::is_trivially_copyable_v<SenTwinSceneSwitchResponse>,"Scene switch ABI must contain bounded values only");
    require(sizeof(SenTwinCameraToken)==152 && sizeof(SenTwinCoordinateRequest)==216 && sizeof(SenTwinCoordinateResponse)==208 &&
        offsetof(SenTwinNativeCallbackTable,CoordinateQuery)==104,"Coordinate ABI layout changed");
    require(sizeof(SenTwinLocalLightToken)==168 && sizeof(SenTwinLocalLightRequest)==200 && sizeof(SenTwinLocalLightResponse)==216 &&
        offsetof(SenTwinLocalLightToken,ObjectId)==40 && offsetof(SenTwinLocalLightResponse,R)==184 &&
        offsetof(SenTwinNativeCallbackTable,LocalLightQuery)==112 && std::is_trivially_copyable_v<SenTwinLocalLightToken>,
        "Local light ABI values/layout changed");
    std::cout << "NativeManagedBridge ABI layout tests passed\n";
    return 0;
}
