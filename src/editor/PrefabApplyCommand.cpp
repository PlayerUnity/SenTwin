#include "PrefabApplyCommand.h"
#include "EditorCommandStack.h"
#include "../assets/prefab/PrefabAssetSerializer.h"
#include "../assets/prefab/ModelPrefabVariant.h"
#include "../scene/Scene.h"

#include <algorithm>
#include <functional>

namespace sentwin::editor {
namespace {
using namespace sentwin::scene;
using sentwin::assets::PrefabAssetSerializer;
namespace fs = std::filesystem;

EditorCommandResult refused(std::string error) {
    return EditorCommandResult::failed(std::move(error), EditorCommandStatus::InvalidProperty);
}

class PrefabApplyCommand final : public IEditorCommand {
public:
    PrefabApplyCommand(const PrefabApplyPlan& plan, std::string replacement)
        : asset_(plan.asset_uuid), root_(plan.initiating_instance_root_id), before_(plan.source_file_bytes),
          after_(std::move(replacement)), node_(plan.node_id), variant_(plan.variant) {
        metadata_.name = variant_ ? "Apply Prefab Variant Material" : "Apply Prefab Camera Field of View";
        if (variant_) variant_->replacement_bytes = {};
        metadata_.target_scene_id = plan.scope.scene_identity;
        bind_command_scope(plan.scope);
        changes_.reserve(plan.current_scene_impact.size());
        for (const auto& impact : plan.current_scene_impact)
            changes_.push_back({impact.instance_root_id, impact.instance_node_id, plan.node_id,
                impact.current_value, impact.predicted_value});
    }
    const EditorCommandMetadata& metadata() const noexcept override { return metadata_; }
    std::string diagnostic_target_id() const override { return root_.value(); }
    bool requires_reserved_history() const noexcept override { return true; }
    std::size_t estimated_snapshot_bytes() const noexcept override {
        auto bytes = sizeof(*this) + before_.capacity() + after_.capacity() + asset_.uuid.capacity() +
            root_.value().capacity() + metadata_.name.capacity() + metadata_.target_scene_id.capacity() +
            changes_.capacity() * sizeof(PrefabCameraChange);
        for (const auto& change : changes_)
            bytes += change.instance_root_id.value().capacity() + change.object_id.value().capacity() +
                change.node_id.value.capacity();
        bytes += node_.value.capacity();
        if (variant_) {
            bytes += variant_->slot_id.capacity() + variant_->base_generation.capacity() +
                variant_->template_material.uuid.capacity() + variant_->proposed_material.uuid.capacity() +
                variant_->replacement_bytes.capacity() + variant_->changes.capacity() * sizeof(PrefabMaterialChange);
            for (const auto& change : variant_->changes)
                bytes += change.instance_root_id.value().capacity() + change.object_id.value().capacity() +
                    change.expected_override.capacity() + change.next_override.capacity();
        }
        return bytes;
    }
    EditorCommandResult execute(EditorCommandContext& context) override { return apply(context, true); }
    EditorCommandResult undo(EditorCommandContext& context) override { return apply(context, false); }
    EditorCommandResult redo(EditorCommandContext& context) override { return apply(context, true); }

private:
    EditorCommandResult apply(EditorCommandContext& context, bool forward) {
        const auto scope = validate_command_scope(command_scope(), context.command_scope());
        if (!scope.success) return refused(scope.error);
        auto* resolver = dynamic_cast<IPrefabApplyCommandResolver*>(context.target_resolver);
        auto* scene = resolver ? resolver->prefab_apply_scene() : nullptr;
        if (!scene || scene->asset_manager().project_context().runtime_read_only ||
            scene->asset_manager().project_context().project_uuid != command_scope().project_uuid)
            return refused("Prefab Apply Scene or Project is no longer editable");
        if (!variant_ && scene->is_generated_model_prefab_member(root_))
            return refused("Generated Model Prefabs are read-only. Change import settings in Project.");

        fs::path path;
        std::string error;
        if (resolve_prefab_apply_source(*scene, asset_, path, error) != PrefabApplyStatus::Ready)
            return refused(std::move(error));
        if (variant_) return apply_variant(*scene, *resolver, path, forward);
        auto roots = scene->prefab_instance_roots(asset_.uuid);
        std::ranges::sort(roots, {}, &GameObjectId::value);
        if (!std::ranges::equal(roots, changes_, {}, std::identity{}, &PrefabCameraChange::instance_root_id))
            return refused("The Prefab instances in the open Scene have changed");

        const auto& expected = forward ? before_ : after_;
        const auto& replacement = forward ? after_ : before_;
        auto next = std::make_shared<PrefabData>();
        PrefabData previous;
        std::string baseline;
        if (!PrefabAssetSerializer::deserialize_from_utf8(expected, previous, &error) ||
            !PrefabAssetSerializer::deserialize_from_utf8(replacement, *next, &error) ||
            previous.asset_uuid != asset_ || next->asset_uuid != asset_ ||
            !PrefabAssetSerializer::serialize_to_utf8(previous, baseline, &error))
            return refused("Invalid Prefab Apply history source: " + error);
        auto changes = changes_;
        if (!forward)
            for (auto& change : changes) std::swap(change.expected_fov, change.next_fov);
        PreparedPrefabCameraSync prepared;
        if (!resolver->prepare_prefab_apply_sync(*scene, baseline, std::move(next), changes, prepared, error))
            return refused(std::move(error));

        auto success = EditorCommandResult::ok();
        if (!resolver->publish_prefab_apply_source(path, expected, replacement, error))
            return refused(std::move(error));
        // All checks, allocations, and fallible Scene work are finished. The
        // main thread has held the prepared slots through the file transaction.
        prepared.commit();
        return success;
    }

    EditorCommandResult apply_variant(Scene& scene, IPrefabApplyCommandResolver& resolver,
        const fs::path& path, bool forward) {
        const auto& expected = forward ? before_ : after_;
        const auto& replacement = forward ? after_ : before_;
        const auto& assets = scene.asset_manager();
        sentwin::assets::ModelPrefabVariant current;
        std::string bytes, error;
        if (!PrefabAssetSerializer::load_variant(path, current, &error, &bytes) ||
            current.asset != asset_ || bytes != expected)
            return refused("The Variant source changed outside this command. " + error);
        const auto* base = assets.persistent_artifact_registry().find_model_prefab(current.base.uuid);
        if (!base || base->model_generation != variant_->base_generation)
            return refused("The Variant base was reimported. This Apply history has expired.");
        const auto next_document = sentwin::assets::read_model_prefab_variant(nlohmann::json::parse(replacement));
        PrefabData previous;
        auto next = std::make_shared<PrefabData>();
        if (next_document.asset != asset_ || next_document.base != current.base ||
            !resolve_model_prefab_variant(current, assets.persistent_artifact_registry(),
                assets.project_context().artifact_root(), previous, &error) ||
            !resolve_model_prefab_variant(next_document, assets.persistent_artifact_registry(),
                assets.project_context().artifact_root(), *next, &error))
            return refused("The Variant template is unavailable. " + error);
        auto changes = variant_->changes;
        if (!forward)
            for (auto& change : changes) std::swap(change.expected_override, change.next_override);
        PreparedPrefabMaterialSync prepared;
        if (!PrefabInstanceSyncService::prepare_variant_material_sync(scene, previous, std::move(next),
            node_, variant_->slot_id, changes, prepared, error))
            return refused(std::move(error));
        auto success = EditorCommandResult::ok();
        if (!resolver.publish_prefab_apply_source(path, expected, replacement, error))
            return refused(std::move(error));
        prepared.commit();
        return success;
    }

    EditorCommandMetadata metadata_;
    AssetHandle asset_;
    GameObjectId root_;
    std::string before_, after_;
    PrefabNodeId node_;
    std::optional<PrefabVariantApply> variant_;
    std::vector<PrefabCameraChange> changes_;
};
} // namespace

bool IPrefabApplyCommandResolver::publish_prefab_apply_source(const fs::path& path,
    std::string_view expected, std::string_view replacement, std::string& error) {
    return PrefabAssetSerializer::replace_apply_source(path, expected, replacement, error);
}

bool IPrefabApplyCommandResolver::prepare_prefab_apply_sync(Scene& scene, std::string_view expected_baseline,
    std::shared_ptr<const PrefabData> next, std::span<const PrefabCameraChange> changes,
    PreparedPrefabCameraSync& prepared, std::string& error) {
    return PrefabInstanceSyncService::prepare_camera_sync(scene, expected_baseline,
        std::move(next), changes, prepared, error);
}

EditorCommandResult submit_prefab_apply_plan(const PrefabApplyPlan& plan, EditorCommandStack& stack,
    EditorCommandContext& context) {
    const auto scope = validate_command_scope(plan.scope, context.command_scope());
    if (!scope.success) return refused(scope.error);
    if (stack.current_command_scope() != plan.scope || !stack.accepting_commands() ||
        stack.dangerous_operations_blocked())
        return refused("Prefab Apply history is unavailable in the current editing Scope");
    auto* resolver = dynamic_cast<IPrefabApplyCommandResolver*>(context.target_resolver);
    auto* scene = resolver ? resolver->prefab_apply_scene() : nullptr;
    if (!scene) return refused("Prefab Apply Scene is no longer editable");
    const auto checked = revalidate_prefab_apply_plan(*scene, context.command_scope(), plan);
    if (!checked.plan) return refused(checked.diagnostic);
    const auto& current = *checked.plan;
    if (current.variant)
        return stack.execute(std::make_unique<PrefabApplyCommand>(current, current.variant->replacement_bytes), context);

    PrefabData updated;
    std::string bytes, error;
    if (!PrefabAssetSerializer::deserialize_from_utf8(current.source_baseline_utf8, updated, &error))
        return refused(std::move(error));
    const auto node = std::ranges::find(updated.nodes, current.node_id, &PrefabNodeData::id);
    if (node == updated.nodes.end()) return refused("The template Camera node has expired");
    for (auto& component : node->components) {
        auto* camera = std::get_if<CameraSnapshot>(&component);
        if (!camera) continue;
        camera->field_of_view_degrees = current.proposed_value;
        if (!PrefabAssetSerializer::serialize_to_utf8(updated, bytes, &error, 2))
            return refused(std::move(error));
        bytes.push_back('\n');
        return stack.execute(std::make_unique<PrefabApplyCommand>(current, std::move(bytes)), context);
    }
    return refused("The template Camera component has expired");
}
} // namespace sentwin::editor
