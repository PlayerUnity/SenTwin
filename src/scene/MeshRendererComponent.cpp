#include "MeshRendererComponent.h"

#include <utility>
#include <atomic>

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
    auto result = std::make_unique<MeshRendererComponent>(mesh_, material_ref_, material_);
    result->set_embedded_model(embedded_model_);
    return result;
}

void MeshRendererComponent::set_embedded_model(std::optional<sentwin::scene::EmbeddedModelMesh> value) noexcept {
    static std::atomic_uint64_t generation{0};
    embedded_model_ = std::move(value);
    embedded_request_generation_ = embedded_model_ ? ++generation : 0;
}

void MeshRendererComponent::set_embedded_material_override(
    const std::string& slot, const std::string& uuid) {
    if (uuid.empty()) embedded_model_->material_overrides.erase(slot);
    else embedded_model_->material_overrides.insert_or_assign(slot, uuid);
}
