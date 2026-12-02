#pragma once

#include <cstdint>
#include <filesystem>

namespace sentwin::editor {

class EditorSceneDocumentState {
public:
    void reset(
        const std::filesystem::path& path,
        uint64_t fingerprint);
    void clear();
    void mark_saved(uint64_t fingerprint);
    void mark_modified();
    void mark_scene_mutated(uint64_t current_fingerprint);
    void set_path(const std::filesystem::path& path);
    bool apply_move(
        const std::filesystem::path& source,
        const std::filesystem::path& destination);
    bool apply_delete(const std::filesystem::path& path);

    bool modified(uint64_t current_fingerprint) const;
    const std::filesystem::path& path() const { return path_; }
    bool source_missing() const { return source_missing_; }

private:
    static bool same_path(
        const std::filesystem::path& left,
        const std::filesystem::path& right);

    std::filesystem::path path_;
    uint64_t saved_fingerprint_ = 0;
    bool source_missing_ = false;
    bool explicitly_modified_ = false;
};

} // namespace sentwin::editor
