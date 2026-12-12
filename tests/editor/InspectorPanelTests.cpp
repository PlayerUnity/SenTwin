#include "editor/InspectorPanel.h" // must be independently includable
#include "editor/HierarchyPanel.h"
#include "HierarchyTestTarget.h"
#include "editor/InspectorComponentMenu.h"
#include "editor/EditorI18n.h"
#include "editor/EditorTheme.h"
#include "editor/PrefabInstanceCommand.h"
#include "editor/InspectorPrefabSection.h"
#include "editor/InspectorSelectionEdit.h"
#include "editor/ComponentPropertyCommand.h"
#include "editor/AddComponentCommand.h"
#include "editor/RemoveComponentCommand.h"
#include "runtime/RuntimeBehaviorRegistry.h"
#include "scene/ComponentPropertyRegistry.h"
#include "scene/DirectionalLightComponent.h"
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
struct PanelTarget : sentwin::tests::HierarchyTestTarget, IPrefabInstanceCommandResolver,
    IComponentPropertyCommandTargetResolver, IInspectorComponentBatchResolver,
    IAddComponentCommandTargetResolver, IRemoveComponentCommandTargetResolver {
    int prefab_replacements = 0;
    int active_writes = 0, layer_writes = 0, light_writes = 0;
    GameObjectId fail_light_write;
    bool fail_revision = false;
    int component_adds = 0, component_removes = 0, component_restores = 0;
    GameObjectId fail_add, fail_remove, no_change_restore;
    Scene* scene_for_component_batch() override { return &scene; }
    EditorCommandResult add_component_for_command(const GameObjectId& id, ComponentType type,
        sentwin::scene::ComponentSnapshot& created) override {
        ++component_adds;
        if (id == fail_add)
            return EditorCommandResult::failed("controlled add failure", EditorCommandStatus::InvalidProperty);
        const auto result = scene.add_component(id, type);
        if (!result.success()) return EditorCommandResult::failed(result.diagnostic);
        return capture_component_for_command(id, type, created);
    }
    EditorCommandResult capture_component_for_command(const GameObjectId& id, ComponentType type,
        sentwin::scene::ComponentSnapshot& captured) const override {
        const auto* object = scene.game_object(id);
        const auto* component = object ? object->component(type) : nullptr;
        const auto value = component ? sentwin::scene::capture_component_snapshot(*component) : std::nullopt;
        if (!value) return EditorCommandResult::failed("missing component snapshot");
        captured = *value;
        return EditorCommandResult::ok();
    }
    EditorCommandResult remove_component_for_command(const GameObjectId& id, ComponentType type) override {
        ++component_removes;
        if (id == fail_remove)
            return EditorCommandResult::failed("controlled remove failure", EditorCommandStatus::InvalidProperty);
        const auto result = scene.remove_component(id, type);
        return result.success() ? EditorCommandResult::ok() : EditorCommandResult::failed(result.diagnostic);
    }
    EditorCommandResult restore_component_for_command(const GameObjectId& id,
        const sentwin::scene::ComponentSnapshot& snapshot) override {
        ++component_restores;
        if (id == no_change_restore) return EditorCommandResult::no_change();
        const auto result = scene.restore_component(id, snapshot);
        return result.success() ? EditorCommandResult::ok() : EditorCommandResult::failed(result.diagnostic);
    }
    uint64_t record_scene_command_mutation() override {
        return fail_revision ? 0 : HierarchyTestTarget::record_scene_command_mutation();
    }
    EditorCommandResult set_game_object_active(const GameObjectId& id, bool active) override {
        ++active_writes;
        return HierarchyTestTarget::set_game_object_active(id, active);
    }
    EditorCommandResult set_game_object_layer(const GameObjectId& id, uint8_t layer) override {
        ++layer_writes;
        auto* object = scene.game_object(id);
        if (!object) return EditorCommandResult::failed("missing");
        object->set_layer(layer);
        return EditorCommandResult::ok();
    }
    EditorCommandResult validate_component_property(const GameObjectId& id, ComponentType type,
        sentwin::scene::ComponentPropertyId property,
        const sentwin::scene::ComponentPropertyValue& value) const override {
        const auto* object = scene.game_object(id);
        if (!object) return EditorCommandResult::failed("missing object", EditorCommandStatus::TargetMissing);
        if (!object->has_component(type))
            return EditorCommandResult::failed("missing component", EditorCommandStatus::ComponentMissing);
        const auto validation = sentwin::scene::validate_property_value(scene, id, type, property, value);
        return validation.success ? EditorCommandResult::ok()
            : EditorCommandResult::failed(validation.error, EditorCommandStatus::InvalidProperty);
    }
    EditorCommandResult write_component_property(const GameObjectId& id, ComponentType type,
        sentwin::scene::ComponentPropertyId property, const sentwin::scene::ComponentPropertyValue& value) override {
        return write_component_property(id, type, property, value, sentwin::scene::component_property_default_tolerance);
    }
    EditorCommandResult write_component_property_exact(const GameObjectId& id, ComponentType type,
        sentwin::scene::ComponentPropertyId property, const sentwin::scene::ComponentPropertyValue& value) override {
        return write_component_property(id, type, property, value, 0.0f);
    }
    EditorCommandResult write_component_property(const GameObjectId& id, ComponentType type,
        sentwin::scene::ComponentPropertyId property, const sentwin::scene::ComponentPropertyValue& value,
        float equality_tolerance) {
        ++light_writes;
        if (id == fail_light_write && std::get<float>(value) == 8.0f)
            return EditorCommandResult::failed("controlled batch write failure", EditorCommandStatus::InvalidProperty);
        const auto write = sentwin::scene::write_property(scene, id, type, property, value, equality_tolerance);
        return write.success ? EditorCommandResult::ok()
            : EditorCommandResult::failed(write.error, EditorCommandStatus::InvalidProperty);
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
    ImVec2 header_control(const char* label) {
        const auto* window = ImGui::FindWindowByName(i18n::window("Inspector"));
        const auto id = ImHashStr(label, 0, window->ID);
        const float x = header.x + EditorTheme::InspectorRows::field_offset(window->WorkRect.GetWidth()) + 8.0f;
        for (float y = header.y + 4.0f; y < header.y + 85.0f; y += 4.0f) {
            mouse({x, y}, false);
            if (GImGui->HoveredId == id) return {x, y};
        }
        throw std::runtime_error(std::string("native header control not found: ") + label);
    }
    void begin_name() {
        click(header_control("##GameObjectName"));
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

ImVec2 selection_control(Fixture& f, const char* label) {
    const auto* window = ImGui::FindWindowByName(i18n::window("Inspector"));
    const auto scope = InspectorPanel::picker_scope(f.context, {}) + "|" + std::to_string(f.target.selection.change_serial());
    const auto id = ImHashStr(label, 0, ImHashStr(scope.c_str(), 0, window->ID));
    for (float y = f.header.y + 4.0f; y < f.header.y + 180.0f; y += 3.0f) {
        const ImVec2 position{200.0f, y};
        f.mouse(position, false);
        if (GImGui->HoveredId == id) return position;
    }
    throw std::runtime_error(std::string("selection control not found: ") + label);
}

void select_batch_option(Fixture& f, const char* control, const char* option) {
    f.click(selection_control(f, control));
    f.draw();
    check(!GImGui->OpenPopupStack.empty(), "batch combo opens");
    const auto* popup = GImGui->OpenPopupStack.back().Window;
    check(popup != nullptr, "batch combo has a popup");
    const auto id = ImHashStr(option, 0, popup->ID);
    for (float y = popup->DC.CursorStartPos.y; y < popup->Pos.y + popup->Size.y; y += 3.0f) {
        const ImVec2 position{popup->DC.CursorStartPos.x + 12.0f, y};
        f.mouse(position, false);
        if (GImGui->HoveredId == id) { f.click(position); return; }
    }
    throw std::runtime_error(std::string("batch combo option not found: ") + option);
}

void multi_selection_panel_case() {
    using Property = InspectorSelectionProperty;
    Fixture f;
    auto& scene = f.target.scene;
    auto& first = *scene.game_object(f.id);
    auto& second = scene.create_game_object("Second light");
    const auto second_id = second.id();
    first.set_active(false);
    second.set_layer(3);
    check(scene.set_game_object_parent(second_id, f.id), "inactive parent fixture");
    auto* first_light = first.add_component<DirectionalLightComponent>();
    auto* second_light = second.add_component<DirectionalLightComponent>();
    first_light->set_intensity(1);
    second_light->set_intensity(2);
    f.target.selection.select(second_id, true);
    const auto& ids = f.target.selection.selected_ids();
    check(!InspectorSelectionEdit::read(scene, ids, Property::Active).common &&
        !InspectorSelectionEdit::read(scene, ids, Property::Layer).common &&
        !InspectorSelectionEdit::read(scene, ids, Property::LightIntensity).common,
        "authoring Active is mixed even when both selected objects are effectively inactive");
    f.draw(); f.draw();
    check(f.text.find("2 Objects selected") != std::string::npos && f.text.find("Mixed values") != std::string::npos &&
        f.text.find("Intensity") != std::string::npos && f.text.find("Position") == std::string::npos &&
        f.text.find("Add Component") != std::string::npos && f.text.find("Remove Component") != std::string::npos,
        "multi-selection presents mixed fields and the batch component entry points");
    f.asset = true; f.draw();
    check(f.text.find("Objects selected") == std::string::npos, "Project Asset keeps its own Inspector");
    f.asset = false; f.draw(); f.draw();
    f.click(selection_control(f, "SelectionActive"));
    check(!first.active() && second.active() && f.target.active_writes == 0 && f.stack.undo_count() == 0,
        "opening a mixed combo does not assign the primary value");
    f.press(ImGuiKey_Escape); f.draw();
    select_batch_option(f, "SelectionActive", "Enabled");
    check(first.active() && second.active() && f.target.active_writes == 1 && f.stack.undo_count() == 1,
        "Active writes only the changed object and records one command");
    check(f.stack.undo(f.context).success && !first.active() && second.active(), "Active Undo restores authored values");
    check(f.stack.redo(f.context).success && first.active() && second.active(), "Active Redo restores assignment");
    select_batch_option(f, "SelectionLayer", "Layer 3");
    check(first.layer() == 3 && second.layer() == 3 && f.target.layer_writes == 1 && f.stack.undo_count() == 2,
        "Layer writes only the changed object");
    check(f.stack.undo(f.context).success && first.layer() == 0 && second.layer() == 3, "Layer Undo restores distinct values");
    check(f.stack.redo(f.context).success && first.layer() == 3 && second.layer() == 3, "Layer Redo restores assignment");
    const int layer_writes = f.target.layer_writes;
    select_batch_option(f, "SelectionLayer", "Layer 3");
    check(f.target.layer_writes == layer_writes && f.stack.undo_count() == 2, "uniform no-op has no writes or history");

    f.click(selection_control(f, "SelectionLightIntensity"));
    check(f.edit.active() && f.target.light_writes == 0 && first_light->intensity() == 1 && second_light->intensity() == 2,
        "focusing mixed Intensity starts tracking without previewing a value");
    ImGui::GetIO().AddInputCharactersUTF8("2"); f.draw();
    check(first_light->intensity() == 2 && second_light->intensity() == 2 && f.target.light_writes == 1 && f.stack.undo_count() == 2,
        "first typed value previews only changed objects without history");
    ImGui::GetIO().AddInputCharactersUTF8(".5"); f.draw();
    check(first_light->intensity() == 2.5f && second_light->intensity() == 2.5f && f.stack.undo_count() == 2,
        "continued typing updates the same preview");
    f.press(ImGuiKey_Enter);
    check(!f.edit.active() && f.stack.undo_count() == 3 &&
        InspectorSelectionEdit::read(scene, ids, Property::LightIntensity).common == InspectorSelectionValue{2.5f},
        "Enter records one edit and reports the common value");
    check(f.stack.undo(f.context).success && first_light->intensity() == 1 && second_light->intensity() == 2,
        "one Undo restores both original intensities");
    check(f.stack.redo(f.context).success && first_light->intensity() == 2.5f && second_light->intensity() == 2.5f,
        "one Redo restores the last typed value");
    const auto path = std::filesystem::temp_directory_path() /
        ("sentwin-selection-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".scene");
    check(scene.save_to_file(path), "save batch-edited scene");
    Scene reopened;
    reopened.initialize_asset_manager();
    const bool loaded = reopened.load_from_file(path);
    std::filesystem::remove(path);
    check(loaded, "reopen batch-edited scene");
    for (const auto& id : ids) {
        const auto* object = reopened.game_object(id);
        check(object && object->active() && object->layer() == 3 && object->component<DirectionalLightComponent>() &&
            object->component<DirectionalLightComponent>()->intensity() == 2.5f,
            "reopened Scene retained each object's batch-authored values");
    }

    check(f.stack.undo(f.context).success, "restore mixed input for Escape");
    f.click(selection_control(f, "SelectionLightIntensity"));
    ImGui::GetIO().AddInputCharactersUTF8("7"); f.draw();
    check(first_light->intensity() == 7 && second_light->intensity() == 7, "Escape fixture has a native preview");
    f.press(ImGuiKey_Escape);
    check(!f.edit.active() && first_light->intensity() == 1 && second_light->intensity() == 2 &&
        f.stack.undo_count() == 2 && f.stack.redo_count() == 1, "Escape restores distinct values and preserves history");
    second.remove_component(ComponentType::DirectionalLight);
    f.draw();
    check(f.text.find("Intensity") == std::string::npos, "no Intensity without a Directional Light on every object");
}

void multi_selection_failure_cases() {
    Fixture f;
    auto& scene = f.target.scene;
    auto& first = *scene.game_object(f.id);
    auto& second = scene.create_game_object("Second light");
    auto& other = scene.create_game_object("Unrelated light");
    auto* left = first.add_component<DirectionalLightComponent>();
    auto* right = second.add_component<DirectionalLightComponent>();
    auto* unrelated = other.add_component<DirectionalLightComponent>();
    left->set_intensity(1); right->set_intensity(2); unrelated->set_intensity(9);
    const auto& selection = f.target.selection;
    const auto select_pair = [&] {
        f.target.selection.select(second.id()); f.target.selection.select(f.id, true);
    };
    select_pair();
    const auto edit = [&](InspectorPropertyItemEvent event, std::optional<float> value = {}) {
        return InspectorSelectionEdit::intensity(scene, selection, f.stack, f.edit, f.context, event, value).command;
    };
    constexpr float near_one = 1.000001f;
    right->set_intensity(near_one);
    check(!InspectorSelectionEdit::read(scene, selection.selected_ids(), InspectorSelectionProperty::LightIntensity).common &&
        edit({.activated=true}).success && edit({.changed=true}, 1.0f).success && right->intensity() == 1 &&
        edit({.enter=true}, 1.0f).success && f.stack.undo_count() == 1 &&
        f.stack.undo(f.context).success && right->intensity() == near_one,
        "explicit batch input unifies near-equal values and Undo restores the exact original");
    f.stack.clear();
    right->set_intensity(2);
    check(edit({.activated=true}).success && edit({.changed=true}, 4.0f).success, "start continuous preview");
    f.target.selection.select(other.id()); f.target.selection.select(f.id, true);
    check(InspectorSelectionEdit::reconcile(&scene, selection, f.stack, f.edit, f.context, true).success &&
        !f.edit.active() && left->intensity() == 1 && right->intensity() == 2 && unrelated->intensity() == 9,
        "changing the secondary selection with the same primary rolls back old IDs only");
    check(edit({.enter=true, .changed=true}, 5.0f).success && unrelated->intensity() == 9 && f.stack.undo_count() == 0,
        "a stale widget event cannot write to the new selection");
    select_pair();
    f.target.fail_light_write = first.id(); // second writes first, then failure must roll it back.
    check(edit({.activated=true}).success && edit({.changed=true}, 4.0f).success &&
        !edit({.changed=true}, 8.0f).success && !f.edit.active() &&
        left->intensity() == 1 && right->intensity() == 2 && f.stack.undo_count() == 0,
        "failure after a partial update rolls back that update and the entire earlier preview");
    f.target.fail_light_write = {};
    check(edit({.activated=true}).success && edit({.changed=true}, 2.0f).success &&
        second.remove_component(ComponentType::DirectionalLight), "invalidate a no-op participant after preview");
    check(!f.edit.commit_edit(f.stack, f.context).success && !f.edit.active() &&
        left->intensity() == 1 && f.stack.undo_count() == 0,
        "commit preflight includes no-op participants and rolls back surviving preview values");
    right = second.add_component<DirectionalLightComponent>(); right->set_intensity(2);
    check(edit({.activated=true}).success && edit({.changed=true}, 4.0f).success, "preview before Scene switch");
    auto next_context = f.context;
    ++next_context.scene_generation;
    PanelTarget replacement;
    next_context.target_resolver = &replacement;
    auto snapshot = scene.capture_game_object_subtree(first.id());
    check(snapshot && replacement.scene.restore_game_object_snapshot(*snapshot), "new Scene reuses a stable ID");
    auto* new_light = replacement.scene.game_object(first.id())->component<DirectionalLightComponent>();
    new_light->set_intensity(11);
    check(f.edit.cancel_edit(f.context).success && left->intensity() == 1 && right->intensity() == 2,
        "Scene lifecycle cancellation restores the old Scene before replacing it");
    check(edit({.activated=true}).success && edit({.changed=true}, 5.0f).success &&
        InspectorSelectionEdit::reconcile(&replacement.scene, selection, f.stack, f.edit, next_context, true).success &&
        !f.edit.active() && new_light->intensity() == 11, "late cancellation cannot write into another Scene scope");
    left->set_intensity(2); right->set_intensity(2);
    check(edit({.activated=true}).success && edit({.changed=true}, 3.0f).success &&
        edit({.changed=true}, 2.0f).success && edit({.enter=true}, 2.0f).success &&
        !f.edit.active() && left->intensity() == 2 && right->intensity() == 2 && f.stack.undo_count() == 0,
        "reverting a typed preview to the original uniform value creates no history");
    left->set_intensity(1);
    check(edit({.activated=true}).success && edit({.changed=true}, 6.0f).success, "preview before history commit failure");
    f.target.fail_revision = true;
    check(!edit({.enter=true}, 6.0f).success && !f.edit.active() && f.stack.undo_count() == 0 &&
        left->intensity() == 1 && right->intensity() == 2,
        "failed history commit rolls back every preview and records no entry");
}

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
        Log::clear_editor_messages(); f.click(f.header_control("##GameObjectName"));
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

using ComponentAction = InspectorComponentRequest::Kind;

GameObjectId component_batch_target(Scene& scene, const char* name) {
    auto snapshot = scene.make_game_object_snapshot(GameObjectSnapshotKind::Empty);
    snapshot.name = name;
    check(scene.restore_game_object_snapshot(snapshot), "create batch target with authored Transform");
    return snapshot.id;
}

std::string component_id(ComponentType type) {
    return "component:" + std::to_string(static_cast<unsigned>(find_component_descriptor(type)->stable_type_id));
}

InspectorComponentBatchRequest component_request(const Fixture& f, ComponentAction kind, ComponentType type) {
    return {f.context.command_scope(), f.target.selection.selected_ids(), f.target.selection.change_serial(),
        kind, component_id(type)};
}

EditorCommandResult apply_batch(Fixture& f, const InspectorComponentBatchRequest& request, bool editable = true) {
    return InspectorObjectController::batch_component(f.target.scene, f.target.selection, f.stack,
        f.edit, f.context, request, nullptr, nullptr, editable).command;
}

PickerItem batch_item(const Fixture& f, ComponentAction kind, ComponentType type) {
    const auto items = InspectorObjectController::batch_component_items(f.target.scene,
        f.target.selection.selected_ids(), kind, nullptr, nullptr);
    const auto found = std::ranges::find(items, component_id(type), &PickerItem::id);
    check(found != items.end(), "expected component is listed in batch picker");
    return *found;
}

void batch_component_constraints_case() {
    using enum ComponentType;
    using enum ComponentAction;
    Fixture f;
    auto& scene = f.target.scene;
    const auto second = component_batch_target(scene, "Second target");
    f.target.selection.select(second, true);
    check(!batch_item(f, Add, Transform).enabled && !batch_item(f, Remove, Transform).enabled,
        "required Transform is protected for the whole selection");
    check(scene.add_component(second, SphereCollider).success(), "partial component fixture");
    const auto partial_add = batch_item(f, Add, SphereCollider);
    const auto partial_remove = batch_item(f, Remove, SphereCollider);
    check(!partial_add.enabled && partial_add.reason.find("Already added · Second target") != std::string::npos &&
        !partial_remove.enabled && partial_remove.reason.find("Component is missing · Equipment") != std::string::npos,
        "partially owned component explains both disabled actions");
    check(!apply_batch(f, component_request(f, Add, SphereCollider)).success &&
        !apply_batch(f, component_request(f, Remove, SphereCollider)).success,
        "direct batch requests cannot skip partially compatible targets");
    const auto conflict = batch_item(f, Add, BoxCollider);
    check(!conflict.enabled && conflict.reason.find("Sphere Collider") != std::string::npos &&
        !apply_batch(f, component_request(f, Add, BoxCollider)).success,
        "a collider conflict on one object disables Add before touching the other");
    check(scene.add_component(f.id, UIRect).success(), "partial dependency fixture");
    const auto dependency = batch_item(f, Add, UIImage);
    check(!dependency.enabled && dependency.reason.find("Missing dependency (UI Rect)") != std::string::npos &&
        !apply_batch(f, component_request(f, Add, UIImage)).success,
        "missing dependency disables whole Add");
    check(scene.add_component(second, UIRect).success() && scene.add_component(second, UIImage).success(),
        "common component with dependent fixture");
    const auto required = batch_item(f, Remove, UIRect);
    check(!required.enabled && required.reason.find("Required by another component (UI Image)") != std::string::npos &&
        !apply_batch(f, component_request(f, Remove, UIRect)).success,
        "dependent component on one object disables common Remove");
    const auto request = component_request(f, Add, Camera);
    check(!apply_batch(f, request, false).success, "read-only editor cannot execute batch");
    f.target.selection.select_model_node(second, 0);
    check(!apply_batch(f, request).success, "ModelNode cannot edit its owner through expired batch request");
    f.target.selection.select(f.id);
    f.target.selection.select(second, true);
    check(!apply_batch(f, request).success, "reselected IDs still have an expired interaction serial");
    const auto expired = component_request(f, Add, Camera);
    check(scene.remove_game_object_for_command(second) && !apply_batch(f, expired).success &&
        f.target.component_adds == 0 && f.target.component_removes == 0 && f.stack.undo_count() == 0 &&
        !f.target.revision.is_modified(), "whole preflight rejects invalid targets before any mutation");
}

void batch_component_prefab_case() {
    using namespace sentwin::scene;
    Fixture f;
    auto& scene = f.target.scene;
    const auto root = component_batch_target(scene, "Prefab root");
    const auto child = component_batch_target(scene, "Prefab member");
    check(scene.set_game_object_parent(child, root), "Prefab child fixture");
    check(scene.add_component(f.id, ComponentType::Camera).success() &&
        scene.add_component(root, ComponentType::Camera).success() &&
        scene.add_component(child, ComponentType::Camera).success(), "Prefab common Camera fixture");
    const auto built = PrefabDataBuilder::build(scene, root, AssetHandle{"batch-prefab"});
    check(built.success(), "build batch Prefab fixture");
    PrefabInstanceIdentity identity{built.data->asset_uuid, root, {}};
    for (const auto& [id, node] : built.game_object_to_prefab_node) identity.nodes.push_back({node, id});
    check(scene.attach_prefab_instance(identity, true), "attach missing-source Prefab fixture");
    for (const auto& id : {root, child}) {
        f.target.selection.select(f.id);
        f.target.selection.select(id, true);
        const auto add = batch_item(f, ComponentAction::Add, ComponentType::PointLight);
        const auto remove = batch_item(f, ComponentAction::Remove, ComponentType::Camera);
        check(!add.enabled && !remove.enabled && add.reason.find("Prefab instance structure is read-only.") != std::string::npos &&
            remove.reason == add.reason, "Prefab root and member expose the structure restriction");
        check(!apply_batch(f, component_request(f, ComponentAction::Add, ComponentType::PointLight)).success &&
            !apply_batch(f, component_request(f, ComponentAction::Remove, ComponentType::Camera)).success,
            "batch command cannot change Prefab root or member structure");
    }
    check(f.target.component_adds == 0 && f.target.component_removes == 0 && f.stack.undo_count() == 0,
        "Prefab preflight rejected before command mutations");
}

void batch_component_panel_case() {
    using enum ComponentType;
    using enum ComponentAction;
    Fixture f;
    auto& scene = f.target.scene;
    const auto second = component_batch_target(scene, "Second camera");
    f.target.selection.select(second, true);
    f.draw(); f.draw();
    const auto open = [&](const char* label) {
        f.click(f.locate_button(label));
        f.draw();
        check(f.panel.add_popup_open(), "batch component picker opened");
    };
    const auto choose_camera = [&](const char* label, ComponentAction kind) {
        open(label);
        ImGui::GetIO().AddInputCharactersUTF8("Camera");
        f.draw();
        f.key(ImGuiKey_Enter, true);
        const auto request = f.result.component_batch;
        check(request && !f.result.component && request->kind == kind && request->choice == component_id(Camera) &&
            request->objects == f.target.selection.selected_ids() && request->scope == f.context.command_scope() &&
            request->selection_serial == f.target.selection.change_serial(), "picker emits one scoped batch request");
        f.key(ImGuiKey_Enter, false);
        return *request;
    };
    open("Add Component");
    const auto third = component_batch_target(scene, "Another object");
    f.target.selection.select(third, true);
    f.target.selection.select(second, true);
    f.draw();
    check(!f.panel.add_popup_open() && !f.result.component_batch, "secondary selection change closes batch picker");
    f.target.selection.remove(third);
    f.draw();
    check(scene.add_component(second, Camera).success(), "temporarily give one target a Camera");
    open("Add Component");
    ImGui::GetIO().AddInputCharactersUTF8("Camera");
    f.draw();
    f.press(ImGuiKey_Enter);
    check(f.panel.add_popup_open() && !f.result.component_batch && f.target.component_adds == 0,
        "keyboard confirmation cannot select a disabled batch candidate");
    f.press(ImGuiKey_Escape);
    check(scene.remove_component(second, Camera).success(), "clear temporary part-owned component");
    const auto added = choose_camera("Add Component", Add);
    check(f.target.component_adds == 0 && f.stack.undo_count() == 0, "batch panel does not change Scene");
    check(apply_batch(f, added).changed() && f.stack.undo_count() == 1 &&
        scene.game_object(f.id)->has_component(Camera) && scene.game_object(second)->has_component(Camera),
        "one Add history entry covers both selected targets");
    check(f.stack.undo(f.context).changed() && !scene.game_object(f.id)->has_component(Camera) &&
        !scene.game_object(second)->has_component(Camera), "one Add Undo removes both components");
    check(f.stack.redo(f.context).changed(), "one Add Redo restores both components");
    scene.game_object(f.id)->component<CameraComponent>()->set_field_of_view_degrees(35);
    scene.game_object(second)->component<CameraComponent>()->set_field_of_view_degrees(65);
    const auto removed = choose_camera("Remove Component", Remove);
    check(f.stack.undo_count() == 1 && scene.game_object(f.id)->has_component(Camera),
        "batch Remove is also deferred until host dispatch");
    check(apply_batch(f, removed).changed() && f.stack.undo_count() == 2 &&
        !scene.game_object(f.id)->has_component(Camera) && !scene.game_object(second)->has_component(Camera),
        "common Remove records one entry and removes both components");
    check(f.stack.undo(f.context).changed() &&
        scene.game_object(f.id)->component<CameraComponent>()->field_of_view_degrees() == 35 &&
        scene.game_object(second)->component<CameraComponent>()->field_of_view_degrees() == 65,
        "Remove Undo restores each object's original component data");
    check(f.stack.redo(f.context).changed() &&
        apply_batch(f, component_request(f, Add, PointLight)).changed(), "redo removal and add a persisted component");
    const auto path = std::filesystem::temp_directory_path() /
        ("sentwin-component-batch-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".scene");
    check(scene.save_to_file(path), "save Scene after component batches");
    Scene reopened;
    reopened.initialize_asset_manager();
    const bool loaded = reopened.load_from_file(path);
    std::filesystem::remove(path);
    check(loaded, "reopen Scene after component batches");
    for (const auto& id : added.objects) {
        const auto* object = reopened.game_object(id);
        check(object && object->has_component(PointLight) && !object->has_component(Camera),
            "reopened Scene preserved addition and removal for each target");
    }
}

void batch_component_rollback_case() {
    using enum ComponentType;
    using enum ComponentAction;
    Fixture f;
    auto& scene = f.target.scene;
    const auto second = component_batch_target(scene, "Second target");
    const auto fallback = component_batch_target(scene, "Fallback Camera");
    check(scene.add_component(fallback, Camera).success(), "fallback Camera fixture");
    f.target.selection.select(second, true);
    const auto add = component_request(f, Add, Camera);
    const auto initial_revision = f.target.revision.current_state_id();
    const auto unchanged_selection = [&] {
        return f.target.selection.selected_ids() == add.objects && f.target.selection.primary_id() == second &&
            f.target.selection.change_serial() == add.selection_serial;
    };
    const auto no_cameras = [&] {
        return !scene.game_object(f.id)->has_component(Camera) && !scene.game_object(second)->has_component(Camera);
    };
    f.target.fail_add = second;
    check(!apply_batch(f, add).success && f.target.component_adds == 2 && f.target.component_removes == 1 &&
        no_cameras() && unchanged_selection() && f.stack.undo_count() == 0 && f.stack.redo_count() == 0 &&
        f.target.revision.current_state_id() == initial_revision, "second Add failure compensates first Add");
    f.target.fail_add = {};
    check(apply_batch(f, add).changed() && f.stack.undo(f.context).changed(), "create redo entry for failure check");
    f.target.no_change_restore = second;
    check(!f.stack.redo(f.context).success && no_cameras() && unchanged_selection() &&
        f.stack.undo_count() == 0 && f.stack.redo_count() == 1 &&
        f.target.revision.current_state_id() == initial_revision, "unexpected NoChange rolls back Redo and keeps history");
    f.target.no_change_restore = {};
    check(f.stack.redo(f.context).changed(), "redo works after recoverable failure");
    f.target.fail_remove = f.id;
    check(!f.stack.undo(f.context).success && scene.game_object(f.id)->has_component(Camera) &&
        scene.game_object(second)->has_component(Camera) && unchanged_selection() &&
        f.stack.undo_count() == 1 && f.stack.redo_count() == 0, "failed Undo restores the target already undone");
    scene.game_camera().game_object_id = f.id;
    auto* camera = scene.game_object(f.id)->component<CameraComponent>();
    camera->set_field_of_view_degrees(41);
    scene.game_object(second)->component<CameraComponent>()->set_field_of_view_degrees(61);
    scene.sync_camera_from_game_object();
    const auto before_remove = f.target.revision.current_state_id();
    const auto remove = component_request(f, Remove, Camera);
    f.target.fail_remove = second;
    const auto restore_count = f.target.component_restores;
    check(!apply_batch(f, remove).success && f.target.component_restores == restore_count + 1 &&
        scene.game_object(f.id)->component<CameraComponent>()->field_of_view_degrees() == 41 &&
        scene.game_object(second)->component<CameraComponent>()->field_of_view_degrees() == 61 &&
        scene.game_camera().game_object_id == f.id && scene.game_camera().field_of_view_degrees == 41 &&
        unchanged_selection() && f.stack.undo_count() == 1 && f.stack.redo_count() == 0 &&
        f.target.revision.current_state_id() == before_remove, "second Remove failure restores original data and current Camera");
    f.target.fail_remove = {};
    f.target.fail_revision = true;
    check(!apply_batch(f, remove).success && scene.game_object(f.id)->has_component(Camera) &&
        scene.game_object(second)->has_component(Camera) && scene.game_camera().game_object_id == f.id &&
        unchanged_selection() && f.stack.undo_count() == 1 && f.stack.redo_count() == 0 &&
        f.target.revision.current_state_id() == before_remove, "unrecorded batch reverses structural changes and preserves history");
}

void batch_configured_behavior_case() {
    using namespace sentwin::runtime;
    Fixture f;
    auto& scene = f.target.scene;
    f.target.selection.select(component_batch_target(scene, "Second Behavior target"), true);
    RuntimeBehaviorRegistry behaviors;
    RuntimeBehaviorDescriptor descriptor;
    descriptor.stable_behavior_type_id = {"test.batch-behavior"};
    descriptor.display_name = "Batch Behavior";
    descriptor.category = "Tests";
    descriptor.factory = [](const auto&) { return std::make_unique<IRuntimeBehavior>(); };
    descriptor.execution_order = 12;
    descriptor.property_descriptors.push_back({"speed", BehaviorPropertyValueType::Float, 4.5f});
    check(behaviors.register_behavior(std::move(descriptor)).success(), "register configured Behavior fixture");
    auto request = component_request(f, ComponentAction::Add, ComponentType::Behavior);
    request.choice = "behavior:test.batch-behavior";
    const auto edited = InspectorObjectController::batch_component(scene, f.target.selection, f.stack, f.edit,
        f.context, request, &behaviors, nullptr, true);
    check(edited.command.changed() && f.stack.undo_count() == 1 &&
        f.stack.undo(f.context).changed() && f.stack.redo(f.context).changed(), "configured Behavior changes as one batch");
    for (const auto& id : request.objects) {
        const auto* behavior = scene.game_object(id)->component<sentwin::scene::BehaviorComponent>();
        check(behavior && behavior->behavior_type_id().value == "test.batch-behavior" &&
            behavior->execution_order() == 12 && behavior->serialized_properties().size() == 1 &&
            std::get<float>(behavior->serialized_properties().front().value) == 4.5f,
            "batch Add preserves registered Behavior configuration");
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
        batch_component_constraints_case();
        batch_component_prefab_case();
        batch_component_panel_case();
        batch_component_rollback_case();
        batch_configured_behavior_case();
        multi_selection_panel_case();
        multi_selection_failure_cases();
        Fixture f; f.draw(); f.draw();
        check(f.text.find("Position") != std::string::npos, "native Transform bypasses legacy component callback");
        check(f.text.find("Scene GameObject") < f.text.find("Physics Layer"),
            "editable GameObject identity precedes its fields");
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
        check(f.text.find("Read-only pump") < f.text.find("Owner GameObject") &&
            f.text.find("Owner GameObject") < f.text.find("Select Owner") &&
            f.text.find("Physics Layer") == std::string::npos && f.text.find("Add Component") == std::string::npos,
            "ModelNode identity and explicit owner selection do not expose owner edits");
        f.authoring = false; f.draw();
        check(f.text.find("Read-only pump") != std::string::npos, "Play preserves source identity");
        f.authoring = true; f.draw();
        f.click(f.header_control("Select Owner"));
        check(!f.target.selection.model_node() && f.target.selection.primary_id() == f.id &&
            f.stack.undo_count() == 0, "only the explicit Select Owner action leaves the read-only route");
        f.target.selection.select_model_node(f.id, 50); f.draw();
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
        check(f.text.find("Select Model...") != std::string::npos &&
            f.text.find("FOV") != std::string::npos, "Model and Camera bypass legacy callback");
        check(f.text.find("Model Instance (GameObject)") < f.text.find("Position") &&
            f.text.find("Position") < f.text.find("Select Model...") && f.text.find("Select Model...") < f.text.find("FOV"),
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
        f.draw();
        const auto name = f.header_control("##GameObjectName");
        const auto enabled = f.header_control("##InspectorObjectActive");
        const auto layer = f.header_control("Physics Layer");
        check(name.x == enabled.x && enabled.x == layer.x && name.y < enabled.y && enabled.y < layer.y,
            "Name, Enabled and Physics Layer share a value column in reading order");
        f.click(enabled);
        check(!object->active() && f.stack.undo_count() == 1, "Header Active uses existing command");
        check(f.stack.undo(f.context).success && object->active(), "Active Undo");
        check(f.stack.redo(f.context).success && !object->active(), "Active Redo");
        check(f.stack.undo(f.context).success && object->active(), "restore Active fixture");
        const InspectorObjectTarget header_target{f.context.command_scope(), f.id};
        f.click(layer); f.draw();
        check(!GImGui->OpenPopupStack.empty(), "Physics Layer opens its native combo");
        const auto* layers = GImGui->OpenPopupStack.back().Window;
        check(layers != nullptr, "Physics Layer menu window");
        const auto layer_id = ImHashStr("Layer 3", 0, layers->ID);
        for (float y = layers->DC.CursorStartPos.y; y < layers->Pos.y + layers->Size.y; y += 4.0f) {
            const ImVec2 option{layers->DC.CursorStartPos.x + 12.0f, y};
            f.mouse(option, false);
            if (GImGui->HoveredId == layer_id) { f.click(option); break; }
        }
        check(object->layer() == 3 && f.stack.undo_count() == 1, "Header Layer uses existing command coordinator");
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
