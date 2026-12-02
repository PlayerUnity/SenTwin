#pragma once

#include "../assets/material/CpuMaterialAsset.h"
#include <map>
#include <sstream>
#include <iomanip>
#include <locale>

// Object-owned bindings, not edits to ModelAsset::material_remaps. Empty means
// inherit the imported/model-asset material. Unknown keys remain orphaned.
using ModelMaterialOverrides = std::map<std::string, std::string>;

// Conservative, versioned source guard. No runtime index or display label is
// sufficient identity. Full canonical text avoids hash collisions; changed
// source content deliberately orphans a binding rather than guessing a match.
inline std::string model_material_source_guard(const sentwin::assets::MaterialAsset& m) {
    std::ostringstream s;
    s.imbue(std::locale::classic());
    s << std::hexfloat << std::quoted(m.name) << ' ' << int(m.workflow);
    for (int i=0;i<4;++i) s << ' ' << m.base_color[i];
    s << ' ' << m.metallic << ' ' << m.roughness;
    for (int i=0;i<3;++i) s << ' ' << m.emissive[i];
    s << ' ' << m.normal_scale << ' ' << m.occlusion_strength << ' ' << int(m.alpha_mode)
      << ' ' << m.alpha_cutoff << ' ' << m.double_sided << ' ' << m.use_vertex_colors;
    // Import texture order is not identity.
    std::map<int,const sentwin::assets::MaterialTextureBinding*> textures;
    for (const auto& t:m.textures) textures.emplace(int(t.semantic),&t);
    for (const auto& [semantic,p]:textures) {
        const auto& t=*p;
        s << ' ' << semantic << ' ' << std::quoted(t.texture_ref.uuid) << ' ' << t.texcoord_set;
        for(int c=0;c<3;++c)for(int r=0;r<3;++r)s << ' ' << t.uv_transform[c][r];
        s << ' ' << int(t.channels.red) << ' ' << int(t.channels.green) << ' ' << int(t.channels.blue)
          << ' ' << int(t.channels.alpha) << ' ' << t.strength;
    }
    return s.str();
}

inline std::string model_material_slot_id(const std::string& model, const std::string& path,
    const std::string& mesh, const std::string& version, uint32_t first, uint32_t count,
    int32_t base, const std::string& source_guard) {
    if(model.empty()||path.empty()||mesh.empty()||version.empty()||source_guard.empty()) return {};
    std::ostringstream s;
    s.imbue(std::locale::classic());
    s << "model-slot-v1 " << std::quoted(model) << ' ' << std::quoted(path) << ' '
      << std::quoted(mesh) << ' ' << std::quoted(version) << ' ' << first << ' ' << count
      << ' ' << base << ' ' << std::quoted(source_guard);
    auto result=s.str();
    return result.size()<=65536?result:std::string{};
}
