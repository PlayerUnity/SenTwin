#pragma once

#include "Component.h"
#include "Material.h"
#include "MeshAsset.h"
#include "../assets/MaterialAsset.h"

#include <memory>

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

    std::unique_ptr<Component> clone() const override;

private:
    MeshRef mesh_;
    MaterialRef material_ref_;
    Material material_;
};
