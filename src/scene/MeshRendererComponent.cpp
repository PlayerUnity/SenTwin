#include "MeshRendererComponent.h"

#include <utility>

MeshRendererComponent::MeshRendererComponent(
    MeshRef mesh,
    MaterialRef material_ref,
    Material material)
    : Component(ComponentType::MeshRenderer),
      mesh_(std::move(mesh)),
      material_ref_(std::move(material_ref)),
      material_(std::move(material)) {
}

std::unique_ptr<Component> MeshRendererComponent::clone() const {
    return std::make_unique<MeshRendererComponent>(
        mesh_,
        material_ref_,
        material_);
}
