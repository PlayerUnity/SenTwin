#pragma once
#include "NativeManagedBridge.h"
namespace sentwin::runtime {
struct RuntimeBehaviorContext;
// No logging, mutations or GPU access. Also used by contract tests.
void execute_camera_query(const RuntimeBehaviorContext&, const SenTwinCoordinateRequest&, SenTwinCoordinateResponse&);
}
