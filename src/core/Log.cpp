#include "Log.h"

#include <cstdlib>
#include "Utf8Path.h"

#include <atomic>
#include <algorithm>
#include <chrono>
#include <deque>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <stdexcept>

#include <spdlog/sinks/base_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>

namespace {
constexpr size_t kMaximumQueuedMessages = 4096;
std::mutex editor_queue_mutex;
std::deque<EditorLogMessage> editor_queue;
std::atomic<uint64_t> next_sequence{1};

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

std::string extract_quoted(std::string_view text, std::string_view key) {
    const size_t begin = text.find(key);
    if (begin == std::string_view::npos) return {};
    const size_t value_begin = begin + key.size();
    const size_t end = text.find('\'', value_begin);
    return end == std::string_view::npos
        ? std::string{} : std::string(text.substr(value_begin, end - value_begin));
}

std::string category_of(std::string_view text) {
    const size_t separator = text.find_first_of(":.");
    if (separator == std::string_view::npos || separator > 48) return "General";
    return std::string(text.substr(0, separator));
}

class EditorLogSink : public spdlog::sinks::base_sink<std::mutex> {
protected:
    void sink_it_(const spdlog::details::log_msg& message) override {
        const std::string text(message.payload.data(), message.payload.size());
        if (Log::is_high_frequency_editor_message(text)) return;
        EditorLogMessage event;
        event.level = message.level >= spdlog::level::err
            ? EditorLogLevel::Error
            : message.level >= spdlog::level::warn
                ? EditorLogLevel::Warning : EditorLogLevel::Info;
        event.category = category_of(text);
        event.text = text;
        event.asset_uuid = extract_quoted(text, "uuid='");
        event.game_object_id = extract_quoted(text, "GameObjectId='");
        if (event.game_object_id.empty())
            event.game_object_id = extract_quoted(text, "game_object_id='");
        if (!message.source.empty()) {
            event.source_file = message.source.filename;
            event.source_line = static_cast<uint32_t>(message.source.line);
        }
        const auto clock = std::chrono::system_clock::to_time_t(
            std::chrono::system_clock::now());
        std::tm local{};
#if defined(_WIN32)
        localtime_s(&local, &clock);
#else
        localtime_r(&clock, &local);
#endif
        char time[16]{};
        std::strftime(time, sizeof(time), "%H:%M:%S", &local);
        event.time = time;
        Log::enqueue_editor_message(std::move(event));
    }
    void flush_() override {}
};

class Utf8PathFileSink : public spdlog::sinks::base_sink<std::mutex> {
public:
    explicit Utf8PathFileSink(const std::filesystem::path& path) {
        stream_.open(path, std::ios::binary | std::ios::app);
        if (!stream_)
            throw std::runtime_error(
                "Cannot open UTF-8 log file: " +
                sentwin::core::path_to_utf8(path));
    }

protected:
    void sink_it_(const spdlog::details::log_msg& message) override {
        spdlog::memory_buf_t formatted;
        formatter_->format(message, formatted);
        stream_.write(formatted.data(),
            static_cast<std::streamsize>(formatted.size()));
    }
    void flush_() override { stream_.flush(); }

private:
    std::ofstream stream_;
};
} // namespace

std::shared_ptr<spdlog::logger> Log::core_logger_;
std::filesystem::path Log::trace_log_path_;

void Log::init(
    const std::filesystem::path& logs_root,
    std::string_view application_name, bool editor_messages) {
    if (logs_root.empty() || !logs_root.is_absolute())
        throw std::invalid_argument(
            "Log root must be an absolute runtime context path");
    std::filesystem::create_directories(logs_root);
    trace_log_path_ = (logs_root /
        (std::string(application_name) + "-" + timestamp_for_filename() +
         ".log")).lexically_normal();
    auto console_sink = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
    auto file_sink = std::make_shared<Utf8PathFileSink>(trace_log_path_);
    console_sink->set_level(spdlog::level::info);
    file_sink->set_level(spdlog::level::trace);
    std::vector<spdlog::sink_ptr> sinks{console_sink, file_sink};
    if (editor_messages) {
        auto editor_sink = std::make_shared<EditorLogSink>();
        editor_sink->set_level(spdlog::level::info);
        sinks.insert(sinks.begin() + 1, std::move(editor_sink));
    }
    core_logger_ = std::make_shared<spdlog::logger>("SenTwin", sinks.begin(), sinks.end());
    spdlog::register_logger(core_logger_);
    core_logger_->set_pattern("[%H:%M:%S.%e] [%^%l%$] %v");
    core_logger_->set_level(spdlog::level::trace);
    core_logger_->flush_on(spdlog::level::warn);
    core_logger_->info("Full trace log file: {}", sentwin::core::path_to_utf8(trace_log_path_));
}

void Log::shutdown() { core_logger_.reset(); spdlog::shutdown(); }
std::shared_ptr<spdlog::logger>& Log::core() { return core_logger_; }

bool Log::render_statistics_enabled() {
    static const bool enabled = [] {
        const auto* value = std::getenv("SENTWIN_RENDER_STATISTICS");
        return value && std::string_view(value) == "1";
    }();
    return enabled;
}

bool Log::enqueue_editor_message(EditorLogMessage message) {
    if (!editor_queue_mutex.try_lock()) return false;
    std::lock_guard<std::mutex> lock(editor_queue_mutex, std::adopt_lock);
    message.sequence = next_sequence.fetch_add(1, std::memory_order_relaxed);
    if (editor_queue.size() >= kMaximumQueuedMessages)
        editor_queue.erase(editor_queue.begin(), editor_queue.begin() + 256);
    editor_queue.push_back(std::move(message));
    return true;
}

std::vector<EditorLogMessage> Log::consume_editor_messages(size_t maximum_count) {
    std::vector<EditorLogMessage> result;
    std::lock_guard<std::mutex> lock(editor_queue_mutex);
    const size_t count = std::min(maximum_count, editor_queue.size());
    result.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        result.push_back(std::move(editor_queue.front()));
        editor_queue.pop_front();
    }
    return result;
}

void Log::clear_editor_messages() {
    std::lock_guard<std::mutex> lock(editor_queue_mutex);
    editor_queue.clear();
}

const std::filesystem::path& Log::trace_log_path() { return trace_log_path_; }

bool Log::is_high_frequency_editor_message(std::string_view text) {
    static constexpr std::string_view patterns[] = {
        "Chunk Residency", "LOD Residency", "Meshlet Visibility",
        "Hi-Z Benchmark", "Memory Residency", "Frame Statistics",
        "Draw Call Classification", "View Render Classification",
        "SENTWIN_PERF_JSON", "RuntimeResourceCleanup",
        "Offscreen render target recreated",
        "Swapchain extent:",
        "Swapchain recreated for framebuffer size",
        "Recreating Vulkan swapchain and dependent renderer resources",
        "Vulkan swapchain and dependent renderer resources recreated",
        "vkAcquireNextImageKHR returned",
        "vkQueuePresentKHR returned"
    };
    return std::any_of(std::begin(patterns), std::end(patterns),
        [text](std::string_view pattern) { return text.find(pattern) != std::string_view::npos; });
}
