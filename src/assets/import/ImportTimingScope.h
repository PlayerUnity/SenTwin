#pragma once
#include <chrono>

namespace sentwin::assets {
struct ImportTimingScope {
    double& milliseconds;
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    bool active = true;
    void finish() {
        if (!active) return;
        milliseconds += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now()-start).count();
        active = false;
    }
    ~ImportTimingScope() { finish(); }
};
}
