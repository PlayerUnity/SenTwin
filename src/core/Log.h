#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include <spdlog/spdlog.h>

enum class EditorLogLevel : uint8_t { Info, Warning, Error };

struct EditorLogMessage {
    uint64_t sequence = 0;
    std::string time;
    EditorLogLevel level = EditorLogLevel::Info;
    std::string category;
    std::string text;
    std::string asset_uuid;
    std::string game_object_id;
    std::string source_file;
    uint32_t source_line = 0;
};

class Log {
public:
    static void init(
        const std::filesystem::path& logs_root,
        std::string_view application_name = "SenTwinEditor", bool editor_messages = true);
    static void shutdown();
    static std::shared_ptr<spdlog::logger>& core();
    static std::vector<EditorLogMessage> consume_editor_messages(
        size_t maximum_count = 128);
    static void clear_editor_messages();
    static bool enqueue_editor_message(EditorLogMessage message);
    static const std::filesystem::path& trace_log_path();
    static bool is_high_frequency_editor_message(std::string_view text);
    static bool render_statistics_enabled();

private:
    static std::shared_ptr<spdlog::logger> core_logger_;
    static std::filesystem::path trace_log_path_;
};

#define SENTWIN_TRACE(...) ::Log::core()->trace(__VA_ARGS__)
#define SENTWIN_INFO(...) ::Log::core()->info(__VA_ARGS__)
#define SENTWIN_WARN(...) ::Log::core()->warn(__VA_ARGS__)
#define SENTWIN_ERROR(...) ::Log::core()->error(__VA_ARGS__)
