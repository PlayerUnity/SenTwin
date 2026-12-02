#pragma once
#include "ScriptInspectorController.h"
#include "ScriptCompilationFeedback.h"
#include "EditorPicker.h"

namespace sentwin::editor {
struct ScriptSourceRequest { std::string asset_uuid; std::filesystem::path path; };
struct ScriptInspectorStatus {
    ScriptCompilationSnapshot compilation;
    ScriptCompileJobState state = ScriptCompileJobState::Idle;
    ScriptCompilationFeedback feedback;
    std::vector<ScriptCompileDiagnostic> diagnostics;
};
struct ScriptDrawerData {
    ScriptInspectorTarget target;
    sentwin::scene::ScriptSnapshot snapshot;
    std::optional<ScriptInspectorType> selected_type;
    std::vector<PickerItem> choices;
    std::string source_path, manifest_error, runtime_state, runtime_diagnostic;
    ScriptCompilationSnapshot compilation;
    ScriptCompileJobState compile_state = ScriptCompileJobState::Idle;
    ScriptCompilationFeedback feedback;
    std::vector<ScriptCompileDiagnostic> diagnostics;
    bool missing = false, runtime_failed = false;
};
struct ScriptDrawerResult {
    std::optional<std::string> choice;
    std::optional<std::filesystem::path> drop;
    std::vector<ScriptInspectorEdit> edits;
    std::vector<ScriptSourceRequest> sources;
};
// Values only, no Scene/compiler/managed objects. Picker belongs to Panel.
ScriptDrawerResult draw_script_component_fields(const ScriptDrawerData&, EditorPickerState&, const std::string& picker_scope, bool read_only);
std::optional<std::filesystem::path> accept_script_asset_drop();
}
