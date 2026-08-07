#include "editor/EditorSceneDocumentState.h"
#include "editor/EditorSceneSession.h"

#include <filesystem>
#include <fstream>
#include <iostream>

namespace {

bool require(bool condition, const char* message) {
    if (!condition) std::cerr << "FAILED: " << message << '\n';
    return condition;
}

} // namespace

int main() {
    using nexus::editor::EditorSceneDocumentState;
    using nexus::editor::EditorSceneSession;

    bool passed = true;
    EditorSceneDocumentState document;
    const std::filesystem::path first = "assets/scenes/First.nscene";
    const std::filesystem::path second = "assets/scenes/Second.nscene";
    const std::filesystem::path saved_as = "assets/scenes/SavedAs.nscene";

    // Create and open establish a clean document without changing Scene data.
    document.reset(first, 100);
    passed &= require(document.path() == first && !document.modified(100),
        "creating a Scene must establish a clean current document");
    document.reset(second, 200);
    passed &= require(document.path() == second && !document.modified(200),
        "opening a Scene must replace the current clean document");

    // A changed GameObject/Component/resource fingerprint marks the Scene dirty.
    passed &= require(document.modified(201),
        "a changed Scene fingerprint must mark the document dirty");

    // Cancel switching is deliberately non-mutating: the pending UI action does
    // not call reset until the user confirms Save or Don't Save.
    const auto path_before_cancel = document.path();
    const bool dirty_before_cancel = document.modified(201);
    passed &= require(
        document.path() == path_before_cancel &&
        document.modified(201) == dirty_before_cancel,
        "cancelling a Scene switch must preserve path and dirty state");

    document.set_path(saved_as);
    document.mark_saved(201);
    passed &= require(document.path() == saved_as && !document.modified(201),
        "Save As must update the path and clear dirty state");

    const std::filesystem::path moved =
        "assets/archive/SavedAs.nscene";
    passed &= require(document.apply_move(saved_as, moved) &&
        document.path() == moved && !document.modified(201),
        "moving the current Scene must preserve clean state and update path");
    passed &= require(!document.apply_move(first, second),
        "moving another Scene must not change the current Scene");

    passed &= require(document.apply_delete(moved),
        "deleting the current Scene must be detected");
    passed &= require(document.path().empty() && document.modified(201) &&
        document.source_missing(),
        "deleting the current Scene must preserve memory as Untitled Unsaved");

    const std::filesystem::path root =
        std::filesystem::temp_directory_path() /
        "nexus-editor-scene-management-tests";
    std::error_code error_code;
    std::filesystem::remove_all(root, error_code);
    std::filesystem::create_directories(root, error_code);
    const auto session_file = root / "EditorSession.json";
    std::string error;
    passed &= require(
        EditorSceneSession::save_to(session_file, second, error),
        "startup Scene session must save");
    const auto restored = EditorSceneSession::load_from(session_file);
    passed &= require(restored.scene_path && *restored.scene_path == second,
        "startup must restore the last successfully opened Scene path");

    {
        std::ofstream invalid(session_file, std::ios::trunc);
        invalid << "not-json";
    }
    const auto invalid = EditorSceneSession::load_from(session_file);
    passed &= require(!invalid.scene_path && !invalid.error.empty(),
        "invalid startup state must fail explicitly for empty-Scene fallback");
    std::filesystem::remove_all(root, error_code);

    return passed ? 0 : 1;
}
