#pragma once

#include "PlayModeIdentity.h"
#include "IEditorCommand.h"
#include "../scene/GameObjectId.h"
#include "../scene/SceneAuthoringSnapshot.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <vector>

namespace sentwin::editor {

struct EditorPlaySelectionSnapshot {
    struct ModelNodeSelection {
        GameObjectId game_object_id;
        std::uint32_t node_index = 0;
    };

    std::vector<GameObjectId> selected_ids;
    GameObjectId primary_id;
    std::optional<ModelNodeSelection> model_node;
};

struct EditorPlayRevisionSnapshot {
    std::uint64_t current_state_id = 0;
    std::uint64_t saved_state_id = 0;
    std::uint64_t next_state_id = 0;
    std::uint64_t mutation_generation = 0;
};

// Owns the Authoring data and the Editor-only state required around one Play
// session. The live EditorCommandStack remains resident and frozen; commands
// are deliberately not copied into this value object.
struct EditorPlaySessionSnapshot {
    sentwin::scene::SceneAuthoringSnapshot authoring_scene;
    AuthoringSceneIdentity authoring_identity;
    EditorCommandScope command_scope;
    std::filesystem::path scene_path;
    EditorPlayRevisionSnapshot revision;
    EditorPlaySelectionSnapshot selection;
};

} // namespace sentwin::editor
