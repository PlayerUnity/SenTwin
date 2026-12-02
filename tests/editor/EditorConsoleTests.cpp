#include "../../src/editor/EditorConsole.h"
#include "../../src/editor/EditorTheme.h"
#include "../../src/editor/ScriptCompilationFeedback.h"

#include <iostream>
#include <thread>

namespace {
bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}
EditorLogMessage message(EditorLogLevel level, std::string text) {
    EditorLogMessage result;
    result.level = level;
    result.category = "Test";
    result.text = std::move(text);
    return result;
}
}

int main() {
    bool passed = true;
    using namespace sentwin::editor;
    auto feedback = script_compilation_feedback(ScriptCompileJobState::Compiling, false, false, true, false, false, 0, 0);
    passed &= require(feedback.busy && !feedback.retry_play && std::string(feedback.label) == "C# compiling", "Compile status precedence failed");
    feedback = script_compilation_feedback(ScriptCompileJobState::Publishing, true, false, false, false, false, 0, 0);
    passed &= require(std::string(feedback.label) == "C# ready after Stop", "Deferred publication status missing");
    feedback = script_compilation_feedback(ScriptCompileJobState::Failed, false, false, true, false, true, 0, 2);
    passed &= require(feedback.failed && feedback.errors == 1 && feedback.warnings == 2 && !feedback.retry_play, "Failure status must override Play check");
    feedback = script_compilation_feedback(ScriptCompileJobState::Completed, false, false, true, true, false, 0, 0);
    passed &= require(feedback.retry_play && !feedback.busy, "Successful Play check must request manual retry");
    feedback = script_compilation_feedback(ScriptCompileJobState::Idle, false, true, true, false, false, 0, 0);
    passed &= require(feedback.busy && !feedback.retry_play && std::string(feedback.label) == "C# checking for Play", "Pending check must explain blocked Play");
    feedback = script_compilation_feedback(ScriptCompileJobState::Completed, false, false, false, true, false, 0, 0);
    passed &= require(!feedback.busy && !feedback.failed && !feedback.retry_play, "Completed status must not queue Play");
    EditorConsoleModel model(3);
    model.append(message(EditorLogLevel::Warning, "Missing Asset uuid='a'"), true);
    model.append(message(EditorLogLevel::Warning, "Missing Asset uuid='a'"), true);
    passed &= require(model.entries().size() == 1 &&
        model.entries().front().repeat_count == 2,
        "Repeated messages were not collapsed");
    model.append(message(EditorLogLevel::Info, "loaded model"), true);
    model.append(message(EditorLogLevel::Error, "load failed"), true);
    passed &= require(model.filtered(false, false, true, "failed").size() == 1,
        "Console level/search filtering failed");
    model.append(message(EditorLogLevel::Info, "fourth"), false);
    passed &= require(model.entries().size() <= 3,
        "Console capacity limit failed");
    passed &= require(Log::is_high_frequency_editor_message(
        "Meshlet Visibility [120 frames]"),
        "High-frequency log isolation failed");
    passed &= require(
        Log::is_high_frequency_editor_message(
            "Offscreen render target recreated: 1280 x 720") &&
        Log::is_high_frequency_editor_message(
            "Swapchain extent: 1604 x 720") &&
        Log::is_high_frequency_editor_message(
            "Swapchain recreated for framebuffer size: 1920 x 1080") &&
        !Log::is_high_frequency_editor_message(
            "Vulkan validation error during resize"),
        "Resize log isolation failed");
    passed &= require(
        EditorTheme::sanitize_dpi_scale(1.0f) == 1.0f &&
        EditorTheme::sanitize_dpi_scale(1.25f) == 1.25f &&
        EditorTheme::sanitize_dpi_scale(1.5f) == 1.5f &&
        EditorTheme::sanitize_dpi_scale(2.0f) == 2.0f &&
        std::string(EditorTheme::asset_icon(".scene", false)) == "[S]" &&
        std::string(EditorTheme::asset_icon(".fbx", false)) == "[M]",
        "Editor Theme DPI or Asset icon mapping failed");

    Log::clear_editor_messages();
    std::vector<std::thread> writers;
    for (int thread = 0; thread < 4; ++thread) {
        writers.emplace_back([thread]() {
            for (int index = 0; index < 100; ++index)
                Log::enqueue_editor_message(message(
                    EditorLogLevel::Info,
                    "thread " + std::to_string(thread)));
        });
    }
    for (auto& writer : writers) writer.join();
    passed &= require(!Log::consume_editor_messages(4096).empty(),
        "Thread-safe Console queue accepted no messages");

    EditorLogMessage asset = message(EditorLogLevel::Error, "asset");
    asset.asset_uuid = "asset-uuid";
    EditorLogMessage object = message(EditorLogLevel::Warning, "object");
    object.game_object_id = "object-id";
    model.clear(); model.append(asset, true); model.append(object, true);
    passed &= require(model.entries()[0].message.asset_uuid == "asset-uuid" &&
        model.entries()[1].message.game_object_id == "object-id",
        "Console location metadata was not retained");
    return passed ? 0 : 1;
}
