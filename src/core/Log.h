#pragma once

#include <memory>
#include <string>
#include <vector>

#include <spdlog/spdlog.h>

class Log {
public:
    static void init();
    static void shutdown();

    static std::shared_ptr<spdlog::logger>& core();
    static std::vector<std::string> editor_messages();
    static void clear_editor_messages();
    static void append_editor_message(std::string message);

private:
    static std::shared_ptr<spdlog::logger> core_logger_;
    static std::vector<std::string> editor_messages_;
};

#define NEXUS_TRACE(...) ::Log::core()->trace(__VA_ARGS__)
#define NEXUS_INFO(...) ::Log::core()->info(__VA_ARGS__)
#define NEXUS_WARN(...) ::Log::core()->warn(__VA_ARGS__)
#define NEXUS_ERROR(...) ::Log::core()->error(__VA_ARGS__)
