#include "Log.h"

#include <mutex>
#include <utility>

#include <spdlog/sinks/base_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>

namespace {

constexpr size_t kMaxEditorLogMessages = 500;
std::mutex editor_log_mutex;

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
    auto console_sink = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
    auto editor_sink = std::make_shared<EditorLogSink>();

    spdlog::sinks_init_list sinks = {
        console_sink,
        editor_sink
    };

    core_logger_ = std::make_shared<spdlog::logger>("Nexus", sinks);
    spdlog::register_logger(core_logger_);
    core_logger_->set_pattern("[%H:%M:%S.%e] [%^%l%$] %v");
    core_logger_->set_level(spdlog::level::trace);
    core_logger_->flush_on(spdlog::level::warn);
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
