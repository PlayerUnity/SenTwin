#include "core/Log.h"
#include "VulkanApp.h"

#include <exception>

int main() {
    Log::init();

    try {
        VulkanApp app;
        app.run();
        Log::shutdown();
        return 0;
    }
    catch (const std::exception& error) {
        NEXUS_ERROR("Fatal error: {}", error.what());
        Log::shutdown();
        return 1;
    }
}
