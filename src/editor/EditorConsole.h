#pragma once

#include "../core/Log.h"

#include <functional>
#include <string>
#include <vector>

struct EditorConsoleEntry {
    EditorLogMessage message;
    uint32_t repeat_count = 1;
};

class EditorConsoleModel {
public:
    explicit EditorConsoleModel(size_t capacity = 2000) : capacity_(capacity) {}
    void append(EditorLogMessage message, bool fold_repeated);
    void clear() { entries_.clear(); }
    const std::vector<EditorConsoleEntry>& entries() const { return entries_; }
    std::vector<const EditorConsoleEntry*> filtered(
        bool info, bool warning, bool error, std::string_view search) const;
    size_t count(EditorLogLevel level) const;
    const EditorConsoleEntry* find(uint64_t sequence) const;

private:
    size_t capacity_ = 2000;
    std::vector<EditorConsoleEntry> entries_;
};

class EditorConsole {
public:
    using LocateAssetCallback = std::function<void(const std::string&)>;
    using LocateObjectCallback = std::function<void(const std::string&)>;
    void draw(
        const LocateAssetCallback& locate_asset,
        const LocateObjectCallback& locate_object);
    bool error_pause_enabled() const noexcept { return error_pause_; }

private:
    EditorConsoleModel model_;
    bool show_info_ = true;
    bool show_warning_ = true;
    bool show_error_ = true;
    bool paused_ = false;
    bool error_pause_ = false;
    bool fold_repeated_ = true;
    bool follow_tail_ = true;
    bool scroll_to_bottom_ = false;
    uint64_t selected_sequence_ = 0;
    float detail_height_ = 96.0f;
    char search_[256]{};
};
