#include "Log.h"

#include <chrono>
#include <filesystem>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <utility>

#include <spdlog/sinks/base_sink.h>
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>

namespace {

constexpr size_t kMaxEditorLogMessages = 500;
std::mutex editor_log_mutex;

std::string timestamp_for_filename() {
    const auto now = std::chrono::system_clock::now();
    const auto time = std::chrono::system_clock::to_time_t(now);
    std::tm local_time{};
#if defined(_WIN32)
    localtime_s(&local_time, &time);
#else
    localtime_r(&time, &local_time);
#endif
    std::ostringstream stream;
    stream << std::put_time(&local_time, "%Y%m%d-%H%M%S");
    return stream.str();
}

class EditorLogSink : public spdlog::sinks::base_sink<std::mutex> {
protected:
    void sink_it_(const spdlog::details::log_msg& message) override {
        spdlog::memory_buf_t formatted;
        formatter_->format(message, formatted);
        Log::append_editor_message(std::string(formatted.data(), formatted.size()));
    }

    void flush_() override {}
};

} // namespace

std::shared_ptr<spdlog::logger> Log::core_logger_;
std::vector<std::string> Log::editor_messages_;

void Log::init() {
    std::filesystem::create_directories("logs");
    const std::string log_path =
        (std::filesystem::path("logs") /
         ("NexusEditor-" + timestamp_for_filename() + ".log")).string();

    auto console_sink = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
    auto editor_sink = std::make_shared<EditorLogSink>();
    auto file_sink =
        std::make_shared<spdlog::sinks::basic_file_sink_mt>(
            log_path, true);

    console_sink->set_level(spdlog::level::info);
    editor_sink->set_level(spdlog::level::info);
    file_sink->set_level(spdlog::level::trace);

    spdlog::sinks_init_list sinks = {
        console_sink,
        editor_sink,
        file_sink
    };

    core_logger_ = std::make_shared<spdlog::logger>("Nexus", sinks);
    spdlog::register_logger(core_logger_);
    core_logger_->set_pattern("[%H:%M:%S.%e] [%^%l%$] %v");
    core_logger_->set_level(spdlog::level::trace);
    core_logger_->flush_on(spdlog::level::warn);
    core_logger_->info("Full trace log file: {}", log_path);
}

void Log::shutdown() {
    core_logger_.reset();
    spdlog::shutdown();
}

std::shared_ptr<spdlog::logger>& Log::core() {
    return core_logger_;
}

std::vector<std::string> Log::editor_messages() {
    std::lock_guard<std::mutex> lock(editor_log_mutex);
    return editor_messages_;
}

void Log::clear_editor_messages() {
    std::lock_guard<std::mutex> lock(editor_log_mutex);
    editor_messages_.clear();
}

void Log::append_editor_message(std::string message) {
    std::lock_guard<std::mutex> lock(editor_log_mutex);
    editor_messages_.push_back(std::move(message));

    if (editor_messages_.size() > kMaxEditorLogMessages) {
        editor_messages_.erase(editor_messages_.begin());
    }
}
