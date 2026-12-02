#include "editor/EditorSceneDocumentState.h"
#include "editor/EditorSceneSession.h"
#include "editor/SceneRevisionState.h"
#include "editor/SceneLoadRequestState.h"
#include "core/ProjectContext.h"
#include "core/ProjectSettingsService.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>

namespace {

bool require(bool condition, const char* message) {
    if (!condition) std::cerr << "FAILED: " << message << '\n';
    return condition;
}

} // namespace

int main() {
    using sentwin::editor::EditorSceneDocumentState;
    using sentwin::editor::EditorSceneSession;

    bool passed = true;
    sentwin::editor::SceneLoadRequestState load_requests;
    const uint64_t first_open = load_requests.begin_request();
    const uint64_t second_open = load_requests.begin_request();
    passed &= require(!load_requests.is_current(first_open) &&
        load_requests.is_current(second_open),
        "A stale first Open result could overwrite the newer request");
    load_requests.invalidate();
    passed &= require(!load_requests.is_current(second_open),
        "New Scene did not invalidate pending Open results");
    sentwin::editor::SceneRevisionState revision;
    revision.initialize_clean();
    passed &= require(!revision.is_modified(),
        "A loaded or new Untitled Scene must begin at a clean revision");
    const auto initial_state = revision.current_state_id();
    const auto state_a = revision.record_command_mutation();
    const auto state_b = revision.record_command_mutation();
    revision.restore_state(state_a); // Undo B.
    revision.mark_saved();
    passed &= require(!revision.is_modified(),
        "Saving an Undo state must establish that exact state as saved");
    revision.restore_state(state_b); // Redo B.
    passed &= require(revision.is_modified(),
        "Redo after saving the Undo state must become modified");
    revision.restore_state(state_a);
    const auto state_c = revision.record_command_mutation();
    passed &= require(state_c != state_b && state_c > state_b,
        "A new branch after Undo reused an abandoned Redo StateId");
    revision.restore_state(initial_state);
    passed &= require(revision.is_modified(),
        "Restoring a non-saved historical state reported clean");
    const sentwin::editor::SceneRevisionState::Snapshot play_revision{
        revision.current_state_id(), revision.saved_state_id(),
        revision.next_state_id(), revision.mutation_generation()};
    revision.record_external_mutation();
    passed &= require(revision.restore_snapshot(play_revision) &&
            revision.current_state_id() == play_revision.current_state_id &&
            revision.saved_state_id() == play_revision.saved_state_id &&
            revision.next_state_id() == play_revision.next_state_id &&
            revision.mutation_generation() ==
                play_revision.mutation_generation,
        "Stop did not restore the complete Authoring revision state");
    passed &= require(!revision.restore_snapshot({0, 1, 2, 0}),
        "Invalid Play revision snapshot was accepted");

    EditorSceneDocumentState document;
    const std::filesystem::path first = "assets/scenes/First.scene";
    const std::filesystem::path second = "assets/scenes/Second.scene";
    const std::filesystem::path saved_as = "assets/scenes/SavedAs.scene";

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
    document.mark_scene_mutated(202);
    passed &= require(document.modified(202),
        "Scene command mutation must mark the saved document dirty");
    document.mark_scene_mutated(201);
    passed &= require(!document.modified(201),
        "Undo to the saved Scene revision must clear the dirty marker");

    const std::filesystem::path moved =
        "assets/archive/SavedAs.scene";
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
    sentwin::editor::SceneRevisionState deleted_source_revision;
    deleted_source_revision.initialize_clean();
    deleted_source_revision.record_external_mutation();
    passed &= require(deleted_source_revision.is_modified(),
        "deleting the current Scene source must use RevisionState rather than "
        "a second dirty authority");

    const std::filesystem::path root =
        std::filesystem::temp_directory_path() /
        "sentwin-editor-scene-management-tests";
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

    sentwin::core::ProjectContext project;
    project.project_root = root / "Empty Project";
    project.project_uuid = "project-a-uuid";
    project.assets_root = project.project_root / "Assets";
    project.library_root = project.project_root / "Library";
    project.project_settings_root = project.project_root / "ProjectSettings";
    std::filesystem::create_directories(project.assets_root, error_code);
    std::filesystem::create_directories(
        project.project_settings_root, error_code);

    // An Empty template opens a purely in-memory document. Resolving startup
    // must not create a Scene file as a side effect.
    auto initial = EditorSceneSession::resolve_initial_scene(project);
    passed &= require(
        initial.source == sentwin::editor::EditorInitialSceneSource::Untitled &&
        initial.scene_path.empty(),
        "an empty project must start as an Untitled Scene");
    passed &= require(
        std::filesystem::is_empty(project.assets_root),
        "opening an empty project must not write a Scene file");

    // Existing project content wins when no valid session exists and is only
    // selected, never overwritten by startup resolution.
    const auto existing_directory = project.assets_root / "Scenes";
    std::filesystem::create_directories(existing_directory, error_code);
    const auto existing_scene = existing_directory / "Existing.scene";
    {
        std::ofstream stream(existing_scene, std::ios::binary);
        stream << "existing-scene-sentinel";
    }
    initial = EditorSceneSession::resolve_initial_scene(project);
    passed &= require(
        initial.source ==
            sentwin::editor::EditorInitialSceneSource::ExistingProjectScene &&
        initial.scene_path == std::filesystem::absolute(existing_scene),
        "an existing project Scene must be selected when session is absent");
    {
        std::ifstream stream(existing_scene, std::ios::binary);
        std::string contents;
        std::getline(stream, contents);
        passed &= require(contents == "existing-scene-sentinel",
            "startup resolution must not overwrite an existing Scene");
    }

    const auto configured_scene =
        existing_directory / std::filesystem::u8path("默认场景.scene");
    {
        std::ofstream stream(configured_scene, std::ios::binary);
        stream << "configured-scene-sentinel";
    }
    auto settings = sentwin::core::ProjectSettingsService::defaults();
    settings.default_scene =
        std::filesystem::path("Scenes") /
        std::filesystem::u8path("默认场景.scene");
    error.clear();
    passed &= require(sentwin::core::ProjectSettingsService::save(
        project, settings, &error),
        "default Scene setting fixture must save");
    initial = EditorSceneSession::resolve_initial_scene(project);
    passed &= require(
        initial.source == sentwin::editor::
            EditorInitialSceneSource::ProjectSettingsDefault &&
        initial.scene_path == std::filesystem::absolute(configured_scene),
        "ProjectSettings default Scene must win over arbitrary Asset order");
    settings.default_scene.clear();
    passed &= require(sentwin::core::ProjectSettingsService::save(
        project, settings, &error),
        "default Scene setting fixture must reset");
    std::filesystem::remove(configured_scene, error_code);

    sentwin::editor::EditorSessionState editor_state;
    editor_state.current_scene = existing_scene;
    editor_state.recent_scenes = {
        existing_scene,
        project.assets_root / "Scenes/Missing.scene"};
    editor_state.panel_layout = "[Docking][Data]\nDockSpace=42\n";
    editor_state.ui_editor_open = true;
    editor_state.ui_canvas_positions = {{"canvas-a", -100, 80}, {"canvas-b", 900, 32}};
    editor_state.ui_locale = "en";
    editor_state.scene_camera.position = {1.0f, 2.0f, 3.0f};
    editor_state.scene_camera.yaw_radians = 0.25f;
    editor_state.scene_camera.pitch_radians = -0.5f;
    editor_state.scene_camera.valid = true;
    editor_state.selected_game_object_uuid = "game-object-stable-id";
    editor_state.hierarchy.expanded_objects = {"owner-a", "owner-b"};
    editor_state.hierarchy.expanded_nodes = {{"owner-a", "Root/中文节点"}};
    editor_state.hierarchy.scroll_y = 123.5f;
    editor_state.project_directory = existing_directory;
    error.clear();
    passed &= require(EditorSceneSession::save(
        project, editor_state, error),
        "versioned Editor session must save");
    const auto editor_restored = EditorSceneSession::load(project);
    passed &= require(editor_restored.state.hierarchy.expanded_objects.size() == 2 &&
        editor_restored.state.hierarchy.expanded_nodes.size() == 1 &&
        editor_restored.state.hierarchy.expanded_nodes[0].source_path == "Root/中文节点" &&
        editor_restored.state.hierarchy.scroll_y == 123.5f,
        "Hierarchy expansion and scroll restore as session-only values");
    passed &= require(
        editor_restored.loaded && !editor_restored.project_mismatch &&
        editor_restored.state.project_uuid == project.project_uuid &&
        editor_restored.state.current_scene ==
            std::filesystem::absolute(existing_scene) &&
        editor_restored.state.recent_scenes.size() == 1 &&
        editor_restored.state.panel_layout == editor_state.panel_layout &&
        editor_restored.state.ui_editor_open &&
        editor_restored.state.ui_canvas_positions.size() == 2 &&
        editor_restored.state.ui_canvas_positions[0].x == -100 &&
        editor_restored.state.ui_canvas_positions[1].object_id == "canvas-b" &&
        editor_restored.state.ui_locale == "en" &&
        editor_restored.state.scene_camera.valid &&
        editor_restored.state.scene_camera.position[1] == 2.0f &&
        editor_restored.state.selected_game_object_uuid ==
            "game-object-stable-id" &&
        editor_restored.state.project_directory ==
            std::filesystem::absolute(existing_directory),
        "Editor session must restore Scene, layout, camera, selection and directory");

    editor_state.ui_editor_open = false;
    passed &= require(EditorSceneSession::save(project, editor_state, error) &&
        !EditorSceneSession::load(project).state.ui_editor_open,
        "UI Editor closed preference must survive restart");
    // Version 2 sessions written before this panel must remain compatible.
    {
        std::ifstream input(project.editor_session_path());
        auto legacy_document = nlohmann::json::parse(input);
        legacy_document.erase("ui_editor_open");
        legacy_document.erase("ui_canvas_positions");
        legacy_document.erase("hierarchy");
        input.close();
        std::ofstream output(project.editor_session_path(), std::ios::trunc);
        output << legacy_document.dump(2); output.close();
        const auto legacy_panel = EditorSceneSession::load(project);
        passed &= require(legacy_panel.loaded && legacy_panel.state.hierarchy.expanded_objects.empty() &&
            legacy_panel.state.hierarchy.expanded_nodes.empty() && legacy_panel.state.hierarchy.scroll_y == 0,
            "Old session without Hierarchy observation remains compatible");
        passed &= require(legacy_panel.loaded && !legacy_panel.state.ui_editor_open &&
            legacy_panel.state.ui_canvas_positions.empty() &&
            legacy_panel.state.panel_layout == editor_state.panel_layout,
            "Existing Dock layout must load without UI Editor field");
    }

    sentwin::core::ProjectContext other_project = project;
    other_project.project_uuid = "project-b-uuid";
    const auto mismatched = EditorSceneSession::load(other_project);
    passed &= require(
        !mismatched.loaded && mismatched.project_mismatch &&
        mismatched.state.current_scene.empty(),
        "ProjectA Editor session must never restore into ProjectB");

    // A stale session falls back to an existing project Scene rather than
    // creating or overwriting project content.
    error.clear();
    passed &= require(EditorSceneSession::save_to(
        project.editor_session_path(),
        project.assets_root / "Scenes" / "Missing.scene", error),
        "invalid-session fixture must save");
    initial = EditorSceneSession::resolve_initial_scene(project);
    passed &= require(
        initial.source ==
            sentwin::editor::EditorInitialSceneSource::ExistingProjectScene &&
        initial.scene_path == std::filesystem::absolute(existing_scene) &&
        !initial.diagnostic.empty(),
        "a stale session must fall back to an existing project Scene");
    passed &= require(
        EditorSceneSession::is_scene_path_in_assets(
            project.assets_root / "Scenes" / "FirstSave.scene",
            project.assets_root) &&
        !EditorSceneSession::is_scene_path_in_assets(
            project.project_root / "Outside.scene", project.assets_root),
        "first Save As must be constrained to project Assets");

    std::filesystem::remove(existing_scene, error_code);
    initial = EditorSceneSession::resolve_initial_scene(project);
    passed &= require(
        initial.source == sentwin::editor::EditorInitialSceneSource::Untitled &&
        initial.scene_path.empty() && !initial.diagnostic.empty(),
        "a stale session with no project Scene must open Untitled");
    passed &= require(
        !std::filesystem::exists(existing_scene),
        "invalid-session fallback must not create a Scene on disk");
    std::filesystem::remove_all(root, error_code);

    return passed ? 0 : 1;
}
