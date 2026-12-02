#include "editor/InspectorPanel.h" // must be independently includable
#include "editor/HierarchyPanel.h"
#include "HierarchyTestTarget.h"
#include "editor/InspectorComponentMenu.h"
#include "editor/EditorI18n.h"
#include "editor/EditorTheme.h"
#include "editor/PrefabInstanceCommand.h"
#include "editor/InspectorPrefabSection.h"
#include "scene/CameraComponent.h"
#include "scene/ModelComponent.h"
#include "scene/ModelInstance.h"
#include "scene/ColliderComponent.h"
#include "scene/RigidbodyComponent.h"
#include <imgui_internal.h>
#include <algorithm>

namespace {
using namespace sentwin::editor;
void check(bool value, const char* why) { if (!value) throw std::runtime_error(why); }
class UnsupportedPanelComponent final : public Component {
public:
    UnsupportedPanelComponent() : Component(ComponentType::Custom) {}
};
struct PanelTarget : sentwin::tests::HierarchyTestTarget, IPrefabInstanceCommandResolver {
    int prefab_replacements = 0;
    EditorCommandResult set_game_object_layer(const GameObjectId& id, uint8_t layer) override {
        auto* object = scene.game_object(id);
        if (!object) return EditorCommandResult::failed("missing");
        object->set_layer(layer);
        return EditorCommandResult::ok();
    }
    EditorCommandResult apply_prefab_instance_state(const sentwin::scene::GameObjectSubtreeSnapshot& snapshot,
        const sentwin::scene::PrefabInstanceIdentity& identity,
        std::shared_ptr<const sentwin::scene::PrefabData> baseline, uint64_t generation, bool unpacked) override {
        if (unpacked) { scene.detach_prefab_instance(identity.instance_root_id); return EditorCommandResult::ok(); }
        scene.detach_prefab_instance(identity.instance_root_id);
        if (!scene.remove_game_object_for_command(identity.instance_root_id)) return EditorCommandResult::failed("missing");
        const auto restored = sentwin::scene::restore_subtree(scene, snapshot,
            snapshot.original_parent_id, snapshot.original_sibling_index);
        if (!restored.success) return EditorCommandResult::failed(restored.error);
        ++prefab_replacements;
        return scene.attach_prefab_instance(identity, false, std::move(baseline), generation)
            ? EditorCommandResult::ok() : EditorCommandResult::failed("attach failed");
    }
};
struct Fixture {
    PanelTarget target;
    HierarchyController names;
    EditorCommandStack stack;
    EditorEditSession edit;
    InspectorPanel panel;
    HierarchyPanel hierarchy;
    bool hierarchy_visible = false;
    InspectorPanelResult result;
    EditorCommandContext context{"inspector-project", "inspector-scene", 1, &target};
    GameObjectId id;
    bool authoring = true, asset = false, material = false, preview = false, collapsed = false;
    bool other_input = false, focus_other = false;
    char other_text[32]{};
    ImGuiID other_id = 0;
    ImVec2 header{}, add{}, camera_menu{}, camera_header{};
    std::string text;
    Fixture() {
        ImGui::CreateContext(); auto& io = ImGui::GetIO(); io.IniFilename = nullptr;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard; // same Escape/popup routing as ImGuiLayer
        io.DisplaySize = {900, 720}; io.DeltaTime = 1.0f / 60;
        io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
        ImGui::GetPlatformIO().Renderer_TextureMaxWidth = 4096;
        ImGui::GetPlatformIO().Renderer_TextureMaxHeight = 4096;
        io.Fonts->AddFontDefault(); EditorTheme::apply(1);
        i18n::set_locale(i18n::Locale::English);
        target.scene.initialize_asset_manager();
        auto snapshot = target.scene.make_game_object_snapshot(GameObjectSnapshotKind::Empty);
        snapshot.name = "Equipment"; id = snapshot.id;
        check(target.scene.restore_game_object_snapshot(snapshot), "fixture object");
        target.selection.select(id); target.revision_enabled = true; target.revision.initialize_clean();
        stack.set_scope(context.command_scope());

    }
    ~Fixture() { ImGui::DestroyContext(); }
    void draw() {
        ImGui::NewFrame();
        if (hierarchy_visible) {
            ImGui::SetNextWindowPos({430, 0}); ImGui::SetNextWindowSize({460, 700});
            HierarchyPanelResult hierarchy_result;
            HierarchyPanelFrame hierarchy_frame{&target.scene, target.selection, names, stack, edit,
                context, hierarchy_result, {}, authoring};
            hierarchy.draw(hierarchy_frame);
        }
        ImGui::SetNextWindowPos({0, 0}); ImGui::SetNextWindowSize({420, 700});
        ImGui::SetNextWindowCollapsed(collapsed, ImGuiCond_Always);
        ImGui::LogToBuffer();
        AssetInspectorFrame asset_data;asset_data.project_uuid=context.project_id;asset_data.project_token=1;
        asset_data.path=material?"assets/material.mat":"assets/missing.model";asset_data.editable=authoring;
        if(material){MaterialAsset m;m.name="Fixture material";m.handle.uuid="fixture-material";asset_data.material=m;}
        // A missing preview exercises the real Asset Panel, no host draw callbacks.
        if(material){preview::AssetPreviewRequest request;request.key={context.project_id,"fixture-material",1,preview::AssetPreviewType::Material,1,1,2};request.project_lifecycle_operation_token=1;request.request_generation=1;asset_data.preview_request=request;}
        InspectorPanelFrame frame{&target.scene, target.selection, names, stack, edit, context,
            authoring, asset, asset_data.path};
        frame.asset=&asset_data;
        panel.draw(frame, result);
        header=ImGui::FindWindowByName(i18n::window("Inspector"))->DC.CursorStartPos;
        text = GImGui->LogBuffer.c_str(); ImGui::LogFinish();
        if (other_input) {
            ImGui::SetNextWindowPos({430, 0}); ImGui::SetNextWindowSize({300, 200});
            ImGui::Begin("Other panel");
            if (focus_other) { ImGui::SetKeyboardFocusHere(); focus_other = false; }
            ImGui::InputText("Other text", other_text, sizeof(other_text));
            other_id = ImGui::GetItemID(); ImGui::End();
        }
        ImGui::Render();
    }
    void mouse(ImVec2 position, bool down) {
        auto& io = ImGui::GetIO(); io.AddMousePosEvent(position.x, position.y);
        io.AddMouseButtonEvent(0, down); draw();
    }
    void click(ImVec2 position) { mouse(position, false); mouse(position, true); mouse(position, false); }
    void key(ImGuiKey key, bool down) { ImGui::GetIO().AddKeyEvent(key, down); draw(); }
    void press(ImGuiKey value) { key(value, true); key(value, false); }
    void locate_add() {
        const auto* window=ImGui::FindWindowByName(i18n::window("Inspector"));
        const auto button=ImHashStr(i18n::text("Add Component"),0,window->ID);
        for(float y=40;y<680;y+=4) {
            mouse({100,y},false); draw();
            if(GImGui->HoveredId==button){add={100,y};return;}
        }
        std::cerr << "Add locator: popups=" << GImGui->OpenPopupStack.Size << " text=" << text << '\n';
        throw std::runtime_error("native Add Component button not found");
    }
    void locate_camera() {
        // Native Drawers no longer expose their geometry through a legacy body callback.
        // Find the actual public ImGui IDs using input, not a new production hook.
        const auto* window=ImGui::FindWindowByName(i18n::window("Inspector"));
        const int type=static_cast<int>(ComponentType::Camera);
        const auto seed=ImHashData(&type,sizeof(type),window->ID);
        const auto title=ImHashStr("###CameraComponent",0,seed),menu=ImHashStr("...",0,seed);
        bool found_title=false,found_menu=false;
        for(float y=40;y<650 && (!found_title||!found_menu);y+=4) {
            if(!found_title) {mouse({75,y},false);draw();if(GImGui->HoveredId==title){camera_header={75,y};found_title=true;}}
            if(!found_menu) {mouse({395,y},false);draw();if(GImGui->HoveredId==menu){camera_menu={395,y};found_menu=true;}}
        }
        if(!found_title||!found_menu)std::cerr<<"Camera title found="<<found_title<<" menu found="<<found_menu<<'\n';
        check(found_title&&found_menu,"native Camera title and menu geometry discoverable");
    }
    void begin_name() {
        click({header.x + 100, header.y + 8});
        check(edit.active() && names.name_target() == id, "Header name uses shared edit session");
        key(ImGuiMod_Ctrl, true); press(ImGuiKey_A); key(ImGuiMod_Ctrl, false);
    }
    ImVec2 locate_button(const char* label) {
        const auto* window = ImGui::FindWindowByName(i18n::window("Inspector"));
        const auto button = ImHashStr(label, 0, window->ID);
        for (float y = 40; y < 680; y += 4) {
            mouse({100, y}, false);
            if (GImGui->HoveredId == button) return {100, y};
        }
        throw std::runtime_error(std::string("native button not found: ") + label);
    }
    ImVec2 locate_menu(ComponentType type) {
        const auto* window = ImGui::FindWindowByName(i18n::window("Inspector"));
        const int value = static_cast<int>(type);
        const auto seed = ImHashData(&value, sizeof(value), window->ID);
        const auto menu = ImHashStr("...", 0, seed);
        for (float y = 40; y < 680; y += 4) {
            mouse({395, y}, false);
            if (GImGui->HoveredId == menu) return {395, y};
        }
        throw std::runtime_error("native component menu not found");
    }
};

void hidden_target_cases() {
    {
        Fixture f; f.draw(); f.draw(); f.begin_name();
        ImGui::GetIO().AddInputCharactersUTF8("Scope preview"); f.draw();
        check(f.edit.active(), "owned rename preview before hidden Scope switch");
        f.collapsed = true; ++f.context.scene_generation; f.stack.set_scope(f.context.command_scope());
        f.draw();
        check(!f.edit.active() && f.stack.undo_count() == 0 && !f.panel.add_popup_open(),
            "hidden Panel cancels stale Scope without host reconcile or history");
    }
    {
        Fixture f; f.draw(); f.draw(); f.begin_name();
        ImGui::GetIO().AddInputCharactersUTF8("Deleted preview"); f.draw();
        f.collapsed = true; check(f.target.scene.remove_game_object_for_command(f.id), "remove hidden edit target");
        f.draw();
        check(!f.edit.active() && f.target.selection.empty() && !f.result.component,
            "hidden Panel clears deleted target/session without host reconcile");
    }
    {
        Fixture f; f.draw(); f.draw(); f.locate_add(); f.click(f.add); f.draw();
        check(f.panel.add_popup_open(), "Picker open before hidden target deletion");
        f.collapsed = true; check(f.target.scene.remove_game_object_for_command(f.id), "delete hidden Picker target");
        f.draw();
        check(!f.panel.add_popup_open() && f.target.selection.empty() && !f.result.component,
            "hidden Panel rejects Picker whose target was deleted");
    }
}

void rename_event_cases() {
    {
        Fixture f; f.draw(); f.draw(); f.begin_name();
        ImGui::GetIO().AddInputCharactersUTF8("Blocked hidden preview"); f.draw();
        f.stack.set_accepting_commands(false); f.collapsed = true; f.draw();
        check(!f.edit.active() && f.stack.undo_count() == 0 && !f.target.revision.is_modified() &&
            f.target.scene.game_object(f.id)->name() == "Equipment",
            "hidden name finish cannot bypass accepting_commands");
    }
    {
        Fixture f; f.hierarchy_visible = true; f.draw(); f.draw(); f.begin_name();
        ImGui::GetIO().AddInputCharactersUTF8("Inspector preview"); f.draw();
        f.hierarchy.begin_rename(*f.target.scene.game_object(f.id)); f.draw(); f.draw();
        check(f.edit.active() && f.names.owns_name_edit(f.edit) && f.stack.undo_count() == 1,
            "Inspector deactivation cannot commit the new Hierarchy rename transaction");
        ImGui::GetIO().AddInputCharactersUTF8("Hierarchy preview"); f.draw();
        check(f.target.scene.game_object(f.id)->name() == "Hierarchy preview", "Hierarchy owns subsequent preview");
        f.press(ImGuiKey_Enter);
        check(!f.edit.active() && f.stack.undo_count() == 2, "both Panels share one session with one history per gesture");
        f.hierarchy.begin_rename(*f.target.scene.game_object(f.id)); f.draw(); f.draw();
        ImGui::GetIO().AddInputCharactersUTF8("Second Hierarchy preview"); f.draw();
        f.begin_name();
        check(f.edit.active() && f.stack.undo_count() == 3, "Hierarchy to Inspector focus transfer keeps new session alive");
        ImGui::GetIO().AddInputCharactersUTF8("Inspector again"); f.draw(); f.press(ImGuiKey_Enter);
        check(!f.edit.active() && f.stack.undo_count() == 4 && f.target.scene.game_object(f.id)->name() == "Inspector again",
            "reverse Panel transfer also uses one history per gesture");
    }
    {
        Fixture f; f.draw(); f.draw();
        const auto original_scope = f.context.command_scope();
        f.context.project_id.clear(); f.stack.set_accepting_commands(false);
        Log::clear_editor_messages();
        for (int frame = 0; frame < 120; ++frame) f.draw();
        const auto messages = Log::consume_editor_messages(4096);
        check(std::none_of(messages.begin(), messages.end(), [](const auto& message) {
            return message.text.find("Object rename failed") != std::string::npos;
        }), "displaying Header under invalid Scope does not report attempted rename");
        check(!f.edit.active() && f.stack.undo_count() == 0 && !f.target.revision.is_modified(),
            "passive invalid-Scope Header does not create edit/history/Dirty");
        // A genuine activation is still rejected and diagnosed, not silently
        // accepted just because the passive path is now quiet.
        Log::clear_editor_messages(); f.click({f.header.x + 100, f.header.y + 8});
        const auto rejected = Log::consume_editor_messages(4096);
        check(std::any_of(rejected.begin(), rejected.end(), [](const auto& message) {
            return message.text.find("Rename Project Scope") != std::string::npos &&
                message.text.find("accepting_commands=false") != std::string::npos;
        }) && !f.edit.active(), "real invalid-Scope Header activation produces targeted diagnostic");
        Log::clear_editor_messages();
        for (int frame = 0; frame < 120; ++frame) f.draw();
        const auto idle_after_rejection = Log::consume_editor_messages(4096);
        check(std::none_of(idle_after_rejection.begin(), idle_after_rejection.end(), [](const auto& message) {
            return message.text.find("Object rename failed") != std::string::npos;
        }), "rejected activation does not repeat the same warning on idle frames");
        f.click({450, 400}); f.context = {original_scope.project_uuid, original_scope.scene_identity,
            original_scope.scene_generation, &f.target}; f.stack.set_accepting_commands(true);
        f.draw(); f.begin_name(); ImGui::GetIO().AddInputCharactersUTF8("After Stop"); f.draw();
        f.press(ImGuiKey_Enter);
        check(f.target.scene.game_object(f.id)->name() == "After Stop" && f.stack.undo_count() == 1,
            "Header edits resume when authoritative lifecycle Scope/acceptance is restored");
        check(f.stack.undo(f.context).success, "Header Undo before buffer sync"); f.draw();
        f.begin_name();
        const auto* state = ImGui::GetInputTextState(GImGui->ActiveId);
        check(state && std::string(state->TextA.Data) == "Equipment", "Undo synchronizes actual Header input buffer");
        f.press(ImGuiKey_Escape);
        check(f.stack.redo(f.context).success, "Header Redo before buffer sync"); f.draw(); f.begin_name();
        state = ImGui::GetInputTextState(GImGui->ActiveId);
        check(state && std::string(state->TextA.Data) == "After Stop", "Redo synchronizes actual Header input buffer");
        f.press(ImGuiKey_Escape);
    }
    {
        Fixture f; f.draw(); f.draw(); f.begin_name();
        ImGui::GetIO().AddInputCharactersUTF8("Focus commit"); f.draw();
        f.click({450, 400});
        check(!f.edit.active() && f.stack.undo_count() == 1 &&
            f.target.scene.game_object(f.id)->name() == "Focus commit", "Header focus loss commits once");
        f.begin_name(); f.press(ImGuiKey_Enter);
        check(f.stack.undo_count() == 1, "unchanged Header Enter adds no history");
        f.begin_name(); ImGui::GetIO().AddInputCharactersUTF8("Selection commit"); f.draw();
        auto other = f.target.scene.make_game_object_snapshot(GameObjectSnapshotKind::Empty);
        check(f.target.scene.restore_game_object_snapshot(other), "selection transition fixture");
        f.target.selection.select(other.id); f.draw();
        check(!f.edit.active() && !f.names.name_target().valid() && f.stack.undo_count() == 2 &&
            f.target.scene.game_object(f.id)->name() == "Selection commit", "selection switch finishes owned rename once");
    }
    for (const bool stale_caller : {false, true}) {
        Fixture f; f.draw(); f.draw(); f.begin_name();
        ImGui::GetIO().AddInputCharactersUTF8("Old Scene preview"); f.draw();
        auto same_id = *f.target.scene.capture_game_object_subtree(f.id);
        check(f.target.scene.remove_game_object_for_command(f.id), "replace old Scene object");
        same_id.name = "New Scene name";
        check(f.target.scene.restore_game_object_snapshot(same_id), "replace with same ID");
        auto next_scope = f.context.command_scope(); ++next_scope.scene_generation;
        f.stack.set_scope(next_scope);
        if (!stale_caller) f.context.scene_generation = next_scope.scene_generation;
        f.collapsed = true;
        f.draw();
        check(!f.edit.active() && !f.names.name_target().valid() && f.stack.undo_count() == 0 &&
            f.target.scene.game_object(f.id)->name() == "New Scene name", "hidden stale name cancels without restoring into new Scene");
    }
}

void prefab_panel_case() {
    using namespace sentwin::scene;
    Fixture f;
    f.target.scene.game_object(f.id)->add_component<CameraComponent>();
    const auto built = PrefabDataBuilder::build(f.target.scene, f.id, AssetHandle{"panel-prefab"});
    check(built.success(), "Prefab Panel fixture");
    auto baseline = std::make_shared<PrefabData>(*built.data);
    PrefabInstanceIdentity identity{baseline->asset_uuid, f.id, {}};
    for (const auto& [id, node] : built.game_object_to_prefab_node) identity.nodes.push_back({node, id});
    check(f.target.scene.attach_prefab_instance(identity, false, baseline, 1), "attach fixture Prefab");
    f.target.scene.game_object(f.id)->set_name("Prefab override");
    f.draw(); f.draw();
    const auto revert = f.locate_button("Revert Prefab Overrides");
    f.click(revert);
    check(f.target.prefab_replacements == 1 && f.target.scene.game_object(f.id)->name() == "Equipment" &&
        f.stack.undo_count() == 1, "mouse Revert uses real Prefab command and replaces Scene subtree once");
    check(f.text.find("Position") == std::string::npos && f.text.find("Add Component") == std::string::npos,
        "Revert stops current details before Header/Drawer use of replaced addresses");
    f.draw(); check(f.text.find("FOV") != std::string::npos, "next frame re-resolves Prefab by stable ID");
    check(f.stack.undo(f.context).success && f.target.scene.game_object(f.id)->name() == "Prefab override", "Prefab Panel Undo");
    check(f.stack.redo(f.context).success && f.target.scene.game_object(f.id)->name() == "Equipment", "Prefab Panel Redo");

    const auto begin_controlled_ui_drag = [&] {
        const auto name = f.target.scene.game_object(f.id)->name();
        check(f.edit.begin_edit({.project_uuid=f.context.project_id, .scene_id=f.context.scene_id,
            .scene_generation=f.context.scene_generation, .game_object_id=f.id,
            .merge_key="ui-rect-drag:"+f.id.value(), .source=EditorEditSource::Other, .before_value=name},
            std::make_unique<RenameGameObjectCommand>(f.context.scene_id, f.id, name, name), f.context).success,
            "controlled shared UI-drag session for cancellation propagation");
    };
    begin_controlled_ui_drag();
    const auto* descriptor = find_component_descriptor(ComponentType::Camera);
    InspectorComponentRequest duplicate{f.context.command_scope(), f.id, InspectorComponentRequest::Kind::Add,
        ComponentType::Camera, "component:"+std::to_string(static_cast<unsigned>(descriptor->stable_type_id))};
    const auto rejected = InspectorObjectController::component(f.target.scene, f.stack, f.edit, f.context,
        duplicate, nullptr, nullptr, true);
    check(!rejected.command.success && rejected.cancelled_ui_drag && !f.edit.active() && f.stack.undo_count() == 1,
        "failed duplicate Add preserves shared UI-drag cancellation without history");
    begin_controlled_ui_drag();
    f.target.scene.game_object(f.id)->add_component<UnsupportedPanelComponent>(); // controlled capture failure
    const auto failed = apply_inspector_prefab(f.target.scene, f.stack, f.edit, f.context,
        f.context.command_scope(), f.id, InspectorPrefabAction::Revert, true);
    check(!failed.edit.command.success && failed.edit.cancelled_ui_drag && !f.edit.active() &&
        f.stack.undo_count() == 1 && f.target.prefab_replacements == 3,
        "failed Prefab prepare preserves cancellation and does not partially replace Scene/history");
}
}

int run_inspector_panel_tests() {
    try {
        Log::init(std::filesystem::temp_directory_path() / "sentwin_inspector_panel_tests", "SenTwinInspectorPanelTests");
        rename_event_cases();
        hidden_target_cases();
        prefab_panel_case();
        Fixture f; f.draw(); f.draw();
        check(f.text.find("Position") != std::string::npos, "native Transform bypasses legacy component callback");
        check(f.stack.undo_count() == 0 && !f.target.revision.is_modified(), "passive UI has no history/Dirty");
        const auto window_id = ImGui::FindWindowByName(i18n::window("Inspector"))->ID;
        i18n::set_locale(i18n::Locale::ChineseSimplified); f.draw();
        check(ImGui::FindWindowByName(i18n::window("Inspector"))->ID == window_id, "locale preserves Inspector window ID");
        i18n::set_locale(i18n::Locale::English);
        f.target.selection.clear(); f.draw();
        check(f.text.find("No GameObject selected") != std::string::npos, "empty selection UI");
        f.target.selection.select(f.id); f.asset = true; f.preview = true; f.draw();
        check(f.text.find("Preview missing")!=std::string::npos && f.text.find("FOV")==std::string::npos,
            "Project missing preview is explicit and must not draw the previously selected object's Inspector");
        f.preview = false; f.draw();
        check(f.text.find("No preview available") != std::string::npos, "unsupported/missing asset UI");
        f.material = true; f.draw(); check(f.text.find("Fixture material")!=std::string::npos, "native material route");
        f.authoring = false; f.draw(); check(f.text.find("Roughness")==std::string::npos, "Play locks material authoring");
        f.asset = false; f.draw(); check(f.text.find("persistent Inspector editing is locked") != std::string::npos, "Play object locked");
        f.authoring = true;
        auto* object = f.target.scene.game_object(f.id);
        ModelInstance instance; instance.nodes().push_back({}); instance.nodes()[0].name = "Read-only pump";
        auto* model = object->add_component<ModelComponent>(); model->set_runtime_instance(&instance);
        f.target.selection.select_model_node(f.id, 0); f.draw();
        check(f.text.find("Source Node (Read Only)") != std::string::npos, "source uses read-only route");
        f.authoring = false; f.draw();
        check(f.text.find("Read-only pump") != std::string::npos, "Play preserves source identity");
        f.authoring = true; f.target.selection.select_model_node(f.id, 50); f.draw();
        check(f.target.selection.empty(), "stale source never promotes owner editing");
        check(f.text.find("Position") == std::string::npos && f.text.find("Add Component") == std::string::npos,
            "invalid ModelNode frame cannot draw editable owner Header/components");
        model->set_runtime_instance(nullptr); f.target.selection.select(f.id);
        object->add_component<BoxColliderComponent>();object->add_component<RigidbodyComponent>();f.draw();
        check(f.text.find("Mass (kg)")!=std::string::npos && f.text.find("Contact Enabled")!=std::string::npos,
            "physics Drawers render natively without host callbacks");
        f.authoring=false;f.draw();
        check(f.text.find("Mass (kg)")==std::string::npos && f.text.find("persistent Inspector editing is locked")!=std::string::npos,
            "Play preserves physics authoring lock");
        f.authoring=true;object->remove_component(ComponentType::Rigidbody);object->remove_component(ComponentType::BoxCollider);f.draw();
        object->add_component<CameraComponent>(); f.draw();
        check(f.text.find("ModelRef") != std::string::npos &&
            f.text.find("FOV") != std::string::npos, "Model and Camera bypass legacy callback");
        check(f.text.find("Position") < f.text.find("ModelRef") && f.text.find("ModelRef") < f.text.find("FOV"),
            "actual component order remains Transform, Model, Camera");
        const auto history_before_constraint = f.stack.undo_count();
        f.click(f.locate_menu(ComponentType::Transform)); f.draw();
        check(!GImGui->OpenPopupStack.empty(), "Transform title menu opens");
        auto* constrained_menu = GImGui->OpenPopupStack.back().Window;
        f.click({constrained_menu->Pos.x + 40, constrained_menu->DC.CursorStartPos.y + 7});
        check(!f.result.component && object->has_component(ComponentType::Transform) &&
            f.stack.undo_count() == history_before_constraint, "nonremovable Transform menu cannot issue Remove");
        f.press(ImGuiKey_Escape); f.draw();
        check(GImGui->OpenPopupStack.empty(), "native Escape closes constrained component menu");
        f.locate_add(); f.click(f.add); f.draw();
        ImGui::GetIO().AddInputCharactersUTF8("Camera"); f.draw(); f.press(ImGuiKey_Enter);
        check(!f.result.component && f.stack.undo_count() == history_before_constraint,
            "existing Camera is disabled in real Add picker");
        f.press(ImGuiKey_Escape); f.draw();
        f.locate_camera();
        f.click(f.camera_header); f.draw();
        check(f.text.find("FOV") == std::string::npos, "native Camera collapse retained by same UI ID");
        // Real Header input, existing Rename command and one shared transaction.
        f.begin_name(); ImGui::GetIO().AddInputCharactersUTF8("Renamed"); f.draw();
        f.press(ImGuiKey_Escape);
        check(object->name() == "Equipment" && !f.edit.active() && f.stack.undo_count() == 0, "Header Escape cancels preview without history");
        f.begin_name(); ImGui::GetIO().AddInputCharactersUTF8("Committed"); f.draw(); f.press(ImGuiKey_Enter);
        check(object->name() == "Committed" && f.stack.undo_count() == 1, "Header rename creates one history");
        check(f.stack.undo(f.context).success && object->name() == "Equipment", "Header rename Undo");
        check(f.stack.redo(f.context).success && object->name() == "Committed", "Header rename Redo");
        check(f.stack.undo(f.context).success, "restore initial Header fixture");
        f.draw(); f.click({f.header.x + 8, f.header.y + 8});
        check(!object->active() && f.stack.undo_count() == 1, "Header Active uses existing command");
        check(f.stack.undo(f.context).success && object->active(), "Active Undo");
        check(f.stack.redo(f.context).success && !object->active(), "Active Redo");
        check(f.stack.undo(f.context).success && object->active(), "restore Active fixture");
        const InspectorObjectTarget header_target{f.context.command_scope(), f.id};
        check(InspectorObjectController::set_layer(f.target.scene, f.stack, f.edit, f.context,
            header_target, 7, true).command.success && object->layer() == 7, "Header Layer uses existing command coordinator");
        check(f.stack.undo(f.context).success && object->layer() == 0, "Header Layer Undo");
        const auto header_history = f.stack.undo_count();
        auto stale_header = header_target; ++stale_header.scope.scene_generation;
        check(!InspectorObjectController::set_active(f.target.scene, f.stack, f.edit, f.context,
            stale_header, false, true).command.success, "stale Header target rejected");
        check(!InspectorObjectController::set_active(f.target.scene, f.stack, f.edit, f.context,
            header_target, false, false).command.success, "read-only Header target rejected");
        check(!InspectorObjectController::set_layer(f.target.scene, f.stack, f.edit, f.context,
            header_target, 32, true).command.success && f.stack.undo_count() == header_history,
            "invalid Header Layer rejected without history");
        f.begin_name(); ImGui::GetIO().AddInputCharactersUTF8("Collapsed commit"); f.draw();
        f.collapsed = true; const auto before_finish = f.edit.stats().committed; f.draw();
        check(!f.edit.active() && f.edit.stats().committed > before_finish, "collapsed Inspector still finishes transaction");
        f.collapsed = false; f.draw();
        f.click(f.camera_menu); f.draw();
        check(!GImGui->OpenPopupStack.empty(), "component title menu opens");
        auto* menu = GImGui->OpenPopupStack.back().Window;
        check(menu != nullptr, "component menu window available");
        f.click({menu->Pos.x + 40, menu->Pos.y + ImGui::GetStyle().WindowPadding.y + 7});
        check(f.result.component && f.result.component->kind == InspectorComponentRequest::Kind::Remove &&
            f.result.component->object == f.id && f.result.component->component == ComponentType::Camera,
            "Remove yields exact target/type request");
        check(object->has_component(ComponentType::Camera), "Remove menu defers Scene mutation to host");
        f.locate_add(); f.click(f.add); f.draw(); check(f.panel.add_popup_open(), "Add UI opens existing picker once");
        const auto count_before = f.stack.undo_count();
        f.key(ImGuiKey_Enter, true);
        check(f.result.component && f.result.component->kind == InspectorComponentRequest::Kind::Add &&
            f.result.component->object == f.id && f.result.component->scope == f.context.command_scope(), "Add yields scoped request");
        check(f.stack.undo_count() == count_before, "Add request does not mutate Scene in Panel");
        f.key(ImGuiKey_Enter, false);
        // A new Hierarchy rename shares EditorEditSource::Inspector, but the
        // collapsed Inspector must not finish a session it never observed owning.
        const auto current_name = object->name();
        check(f.names.edit_name(f.target.scene, f.stack, f.edit, f.context, f.id,
            current_name, "Hierarchy preview", {true, false, false, false, true}).success,
            "controlled foreign name session");
        f.collapsed = true; f.draw();
        check(f.edit.active(), "collapsed Inspector does not commit Hierarchy rename");
        check(f.names.cancel_name_edit(f.edit, f.context).success, "cancel foreign name session");
        f.collapsed = false; f.draw();
        f.click(f.add); f.draw(); f.collapsed = true; ++f.context.scene_generation; f.stack.set_scope(f.context.command_scope()); f.draw();
        check(!f.panel.add_popup_open() && !f.result.component, "hidden Scope change clears picker and requests");
        f.collapsed = false; f.draw(); f.click(f.add); f.draw();
        f.target.selection.select_model_node(f.id, 99); f.draw();
        check(!f.panel.add_popup_open() && !f.result.component, "source change cancels pending Add");
        f.target.selection.select(f.id); check(f.target.scene.remove_game_object_for_command(f.id), "delete fixture target");
        f.draw(); check(f.target.selection.empty() && !f.result.component, "removed target has no stale controls");
        const auto history = f.stack.undo_count();
        const auto revision = f.target.revision.current_state_id();
        InspectorComponentRequest request{f.context.command_scope(), f.id,
            InspectorComponentRequest::Kind::Add, ComponentType::Camera, "component:invalid"};
        check(!InspectorObjectController::component(f.target.scene, f.stack, f.edit, f.context,
            request, nullptr, nullptr, true).command.success, "deleted component target rejected");
        ++request.scope.scene_generation;
        check(!InspectorObjectController::component(f.target.scene, f.stack, f.edit, f.context,
            request, nullptr, nullptr, true).command.success, "stale component Scope rejected");
        request.scope = f.context.command_scope();
        check(!InspectorObjectController::component(f.target.scene, f.stack, f.edit, f.context,
            request, nullptr, nullptr, false).command.success, "read-only component target rejected");
        check(f.stack.undo_count() == history && f.target.revision.current_state_id() == revision,
            "rejected component requests leave history and Revision unchanged");
        f.other_input = true; f.focus_other = true; f.draw(); f.draw();
        check(GImGui->ActiveId == f.other_id, "other panel owns text input");
        f.panel.reset(); f.draw();
        check(GImGui->ActiveId == f.other_id, "Inspector reset preserves other panel input");
        ImGui::GetIO().AddInputCharactersUTF8("x"); f.draw();
        check(std::string(f.other_text) == "x", "other text remains usable after reset");
        std::cout << "InspectorPanel routing/Header/state tests passed\n"; return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
