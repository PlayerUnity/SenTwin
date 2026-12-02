#pragma once

#include "Component.h"
#include "../assets/AssetHandle.h"
#include "ModelMaterialSlot.h"

#include <memory>
#include <utility>

class ModelInstance;

class ModelComponent final : public Component {
public:
    explicit ModelComponent(
        AssetHandle model_ref = {},
        ModelInstance* runtime_instance = nullptr);

    const AssetHandle& model_ref() const { return model_ref_; }
    const ModelMaterialOverrides& material_overrides() const { return material_overrides_; }
    void set_material_overrides(ModelMaterialOverrides values) { material_overrides_=std::move(values); }
    void set_material_override(const std::string& slot, const std::string& uuid) {
        if(uuid.empty()) material_overrides_.erase(slot);
        else material_overrides_[slot]=uuid;
    }
    void set_model_ref(AssetHandle model_ref) {
        model_ref_ = std::move(model_ref);
    }
    ModelInstance* runtime_instance() { return runtime_instance_; }
    const ModelInstance* runtime_instance() const {
        return runtime_instance_;
    }
    void set_runtime_instance(ModelInstance* instance) {
        runtime_instance_ = instance;
    }

    std::unique_ptr<Component> clone() const override;

private:
    AssetHandle model_ref_;
    ModelMaterialOverrides material_overrides_;
    ModelInstance* runtime_instance_ = nullptr;
};
