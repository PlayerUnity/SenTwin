#pragma once
#include "NativeManagedBridge.h"
namespace sentwin::runtime {
struct RuntimeBehaviorContext;
// Synchronous ABI/value translation into the existing mutation gateway.
NativeManagedBridgeResult execute_local_light_query(RuntimeBehaviorContext&,
    const SenTwinLocalLightRequest&, SenTwinLocalLightResponse&);
}
