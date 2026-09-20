#include "editor/preview/MaterialPreviewProvider.h"

#include <cassert>
#include <cmath>
#include <map>
#include <memory>

namespace {

using namespace nexus::editor::preview;

class FakeSource final : public IMaterialPreviewAssetSource {
public:
    std::optional<nexus::assets::MaterialAsset> load_material(
        std::string_view uuid, std::string& error) override {
        if (uuid != material.handle.uuid) {
            error = "missing material";
            return std::nullopt;
        }
        return material;
    }
    std::optional<MaterialPreviewTexture> load_preview_texture(
        std::string_view uuid, std::uint32_t, std::string& error) override {
        const auto found = textures.find(std::string(uuid));
        if (found == textures.end()) {
            error = "missing texture";
            return std::nullopt;
        }
        return found->second;
    }

    nexus::assets::MaterialAsset material;
    std::map<std::string, MaterialPreviewTexture> textures;
};

nexus::assets::MaterialAsset material() {
    nexus::assets::MaterialAsset value;
    value.handle.uuid = "material-1";
    value.name = "Material";
    return value;
}

AssetPreviewRequest request(std::uint64_t dependency_generation = 1) {
    AssetPreviewRequest value;
    value.key.project_uuid = "project";
    value.key.asset_uuid = "material-1";
    value.key.artifact_generation = 2;
    value.key.preview_type = AssetPreviewType::Material;
    value.key.width = 48;
    value.key.height = 48;
    value.key.preview_settings_generation = 1;
    value.key.dependency_generation = dependency_generation;
    value.asset_type = nexus::assets::AssetType::Material;
    value.request_generation = 3;
    return value;
}

double image_energy(const AssetPreviewCpuResult& result) {
    double total = 0.0;
    for (const auto byte : result.rgba8_pixels)
        total += std::to_integer<unsigned char>(byte);
    return total;
}

MaterialPreviewTexture solid(glm::vec4 color,
    nexus::assets::ColorSpace space = nexus::assets::ColorSpace::Linear) {
    return {2, 2, space, std::vector<glm::vec4>(4, color)};
}

void add_binding(nexus::assets::MaterialAsset& value,
    nexus::assets::MaterialTextureSemantic semantic, std::string uuid) {
    nexus::assets::MaterialTextureBinding binding;
    binding.semantic = semantic;
    binding.texture_ref.uuid = std::move(uuid);
    value.textures.push_back(std::move(binding));
}

void test_factors_and_deterministic_sphere() {
    auto source = std::make_shared<FakeSource>();
    source->material = material();
    MaterialPreviewProvider provider(source);
    const auto base = provider.prepare_cpu(request());
    assert(base.ready_for_gpu());
    assert(base.rgba8_pixels.size() == 48u * 48u * 4u);
    const auto repeat = provider.prepare_cpu(request());
    assert(base.rgba8_pixels == repeat.rgba8_pixels);

    source->material.metallic = 1.0f;
    const auto metal = provider.prepare_cpu(request());
    assert(image_energy(base) != image_energy(metal));
    source->material.roughness = 1.0f;
    const auto rough = provider.prepare_cpu(request());
    assert(image_energy(metal) != image_energy(rough));
    source->material.emissive = glm::vec3(2.0f, 0.2f, 0.1f);
    const auto emissive = provider.prepare_cpu(request());
    assert(image_energy(rough) != image_energy(emissive));
}

void test_textures_normal_and_missing_fallback() {
    auto source = std::make_shared<FakeSource>();
    source->material = material();
    add_binding(source->material,
        nexus::assets::MaterialTextureSemantic::BaseColor, "base");
    source->textures["base"] = solid(glm::vec4(0.3f, 0.5f, 0.8f, 1.0f),
        nexus::assets::ColorSpace::Srgb);
    MaterialPreviewProvider provider(source);
    const auto textured = provider.prepare_cpu(request());
    assert(textured.ready_for_gpu());

    add_binding(source->material,
        nexus::assets::MaterialTextureSemantic::Normal, "normal");
    source->textures["normal"] = solid(glm::vec4(1.0f, 0.5f, 0.5f, 1.0f));
    const auto normal = provider.prepare_cpu(request(2));
    assert(image_energy(textured) != image_energy(normal));

    add_binding(source->material,
        nexus::assets::MaterialTextureSemantic::Occlusion, "occlusion");
    source->textures["occlusion"] = solid(glm::vec4(0.1f));
    const auto occluded = provider.prepare_cpu(request(3));
    assert(image_energy(normal) != image_energy(occluded));

    source->textures.erase("base");
    source->textures.erase("normal");
    source->textures.erase("occlusion");
    const auto missing = provider.prepare_cpu(request(4));
    assert(missing.ready_for_gpu());
    assert(!missing.rgba8_pixels.empty());
}

void test_alpha_and_dependency_identity() {
    auto source = std::make_shared<FakeSource>();
    source->material = material();
    source->material.alpha_mode = nexus::assets::AlphaMode::Mask;
    source->material.base_color.a = 0.1f;
    MaterialPreviewProvider provider(source);
    const auto masked = provider.prepare_cpu(request());
    source->material.alpha_mode = nexus::assets::AlphaMode::Opaque;
    const auto opaque = provider.prepare_cpu(request());
    assert(masked.rgba8_pixels != opaque.rgba8_pixels);
    assert(request(1).key != request(2).key);
}

} // namespace

int main() {
    test_factors_and_deterministic_sphere();
    test_textures_normal_and_missing_fallback();
    test_alpha_and_dependency_identity();
    auto source=std::make_shared<FakeSource>();source->material=material();
    MaterialPreviewProvider provider(source);
    auto bad=request();bad.key.width=0;
    assert(provider.prepare_cpu(bad).state==AssetPreviewState::Failed);
    bad=request();bad.key.height=100000;
    assert(provider.prepare_cpu(bad).state==AssetPreviewState::Failed);
    const auto untextured=provider.prepare_cpu(request());
    add_binding(source->material,nexus::assets::MaterialTextureSemantic::Normal,"missing");
    assert(provider.prepare_cpu(request()).rgba8_pixels==untextured.rgba8_pixels);
    source->material.base_color=glm::vec4(0.8f,0.05f,0.1f,1.f);
    assert(provider.prepare_cpu(request()).rgba8_pixels!=untextured.rgba8_pixels);
    add_binding(source->material,nexus::assets::MaterialTextureSemantic::MetallicRoughness,"packed");
    source->textures["packed"]=solid(glm::vec4(1.f,0.2f,0.9f,1.f),nexus::assets::ColorSpace::Srgb);
    source->material.metallic=1.f;
    const auto data_srgb=provider.prepare_cpu(request());
    source->textures["packed"].color_space=nexus::assets::ColorSpace::Linear;
    assert(provider.prepare_cpu(request()).rgba8_pixels==data_srgb.rgba8_pixels);
    source->material.textures.back().channels.blue=nexus::assets::TextureComponent::Zero;
    assert(provider.prepare_cpu(request()).rgba8_pixels!=data_srgb.rgba8_pixels);
    return 0;
}
