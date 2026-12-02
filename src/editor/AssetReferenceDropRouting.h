#pragma once
#include <cstdint>

namespace sentwin::editor {
enum class ProjectAssetDragKind : std::uint8_t { Material, Mesh, Model };
enum class AssetReferenceDropTarget : std::uint8_t {
    SceneBlank, SceneObject, InspectorMaterial, InspectorMesh, InspectorModel
};
enum class AssetReferenceDropAction : std::uint8_t {
    Reject, CreateModelObject, SetMaterialReference,
    SetMeshReference, SetModelReference
};
struct AssetReferenceDropContext {
    ProjectAssetDragKind asset;
    AssetReferenceDropTarget target;
    bool has_mesh_renderer = false;
    bool has_model_component = false;
    bool mesh_binding_ui_supported = false;
};
constexpr AssetReferenceDropAction route_asset_reference_drop(
    const AssetReferenceDropContext& context) noexcept {
    if (context.asset == ProjectAssetDragKind::Material &&
        context.has_mesh_renderer &&
        (context.target == AssetReferenceDropTarget::SceneObject ||
         context.target == AssetReferenceDropTarget::InspectorMaterial))
        return AssetReferenceDropAction::SetMaterialReference;
    if (context.asset == ProjectAssetDragKind::Mesh &&
        context.has_mesh_renderer && context.mesh_binding_ui_supported &&
        context.target == AssetReferenceDropTarget::InspectorMesh)
        return AssetReferenceDropAction::SetMeshReference;
    if (context.asset == ProjectAssetDragKind::Model) {
        if (context.target == AssetReferenceDropTarget::SceneBlank)
            return AssetReferenceDropAction::CreateModelObject;
        if (context.has_model_component &&
            (context.target == AssetReferenceDropTarget::SceneObject ||
             context.target == AssetReferenceDropTarget::InspectorModel))
            return AssetReferenceDropAction::SetModelReference;
    }
    return AssetReferenceDropAction::Reject;
}
} // namespace sentwin::editor
