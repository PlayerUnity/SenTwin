#include "EditorSceneDocumentState.h"

#include <algorithm>
#include <cctype>

namespace sentwin::editor {

namespace {

std::string path_key(const std::filesystem::path& path) {
    std::error_code error;
    std::string key = std::filesystem::absolute(path, error).
        lexically_normal().generic_string();
#ifdef _WIN32
    std::transform(key.begin(), key.end(), key.begin(),
        [](unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
#endif
    return key;
}

} // namespace

void EditorSceneDocumentState::reset(
    const std::filesystem::path& path,
    uint64_t fingerprint) {
    path_ = path;
    saved_fingerprint_ = fingerprint;
    source_missing_ = false;
    explicitly_modified_ = false;
}

void EditorSceneDocumentState::clear() {
    path_.clear();
    saved_fingerprint_ = 0;
    source_missing_ = false;
    explicitly_modified_ = false;
}

void EditorSceneDocumentState::mark_saved(uint64_t fingerprint) {
    saved_fingerprint_ = fingerprint;
    source_missing_ = false;
    explicitly_modified_ = false;
}

void EditorSceneDocumentState::mark_modified() {
    explicitly_modified_ = true;
}

void EditorSceneDocumentState::mark_scene_mutated(
    uint64_t current_fingerprint) {
    // Scene commands are fully represented by the fingerprint. This lets an
    // undo that returns to the saved revision clear the title-bar '*'.
    explicitly_modified_ = current_fingerprint != saved_fingerprint_;
}

void EditorSceneDocumentState::set_path(
    const std::filesystem::path& path) {
    path_ = path;
}

bool EditorSceneDocumentState::same_path(
    const std::filesystem::path& left,
    const std::filesystem::path& right) {
    return !left.empty() && !right.empty() &&
        path_key(left) == path_key(right);
}

bool EditorSceneDocumentState::apply_move(
    const std::filesystem::path& source,
    const std::filesystem::path& destination) {
    if (!same_path(path_, source)) return false;
    path_ = destination;
    return true;
}

bool EditorSceneDocumentState::apply_delete(
    const std::filesystem::path& path) {
    if (!same_path(path_, path)) return false;
    path_.clear();
    source_missing_ = true;
    return true;
}

bool EditorSceneDocumentState::modified(
    uint64_t current_fingerprint) const {
    return source_missing_ || explicitly_modified_ ||
        current_fingerprint != saved_fingerprint_;
}

} // namespace sentwin::editor
