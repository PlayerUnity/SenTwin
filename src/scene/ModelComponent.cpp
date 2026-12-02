#include "ModelComponent.h"

#include <utility>

ModelComponent::ModelComponent(
    AssetHandle model_ref,
    ModelInstance* runtime_instance)
    : Component(ComponentType::Model),
      model_ref_(std::move(model_ref)),
      runtime_instance_(runtime_instance) {
}

std::unique_ptr<Component> ModelComponent::clone() const {
    // Runtime instances are owned by Scene and must be explicitly recreated
    // by the Scene adapter instead of being aliased by a generic clone.
    auto result=std::make_unique<ModelComponent>(model_ref_, nullptr);
    result->material_overrides_=material_overrides_;
    return result;
}
