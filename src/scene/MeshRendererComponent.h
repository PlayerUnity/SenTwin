#pragma once

#include "Component.h"
#include "Material.h"
#include "MeshAsset.h"
#include "EmbeddedModelMesh.h"
#include "../assets/MaterialAsset.h"

#include <memory>
#include <optional>

class MeshRendererComponent final : public Component {
public:
    MeshRendererComponent(
        MeshRef mesh = {},
        MaterialRef material_ref = {},
        Material material = {});

    MeshRef& mesh() { return mesh_; }
    const MeshRef& mesh() const { return mesh_; }
    MaterialRef& material_ref() { return material_ref_; }
    const MaterialRef& material_ref() const { return material_ref_; }
    Material& material() { return material_; }
    const Material& material() const { return material_; }
    const std::optional<sentwin::scene::EmbeddedModelMesh>& embedded_model() const { return embedded_model_; }
    void set_embedded_model(std::optional<sentwin::scene::EmbeddedModelMesh>) noexcept;
    void set_embedded_material_override(const std::string& slot, const std::string& uuid);
    uint64_t embedded_request_generation() const { return embedded_request_generation_; }

    std::unique_ptr<Component> clone() const override;

private:
    MeshRef mesh_;
    MaterialRef material_ref_;
    Material material_;
    std::optional<sentwin::scene::EmbeddedModelMesh> embedded_model_;
    uint64_t embedded_request_generation_ = 0;
};
