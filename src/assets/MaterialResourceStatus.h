#pragma once
#include <string>

namespace sentwin::assets {
// CPU/source resolution, not a claim that every GPU texture is resident.
enum class MaterialResourceState { Unbound, Loading, Resolved, MaterialMissing, TextureMissing, ParseFailed, SaveFailed };
struct MaterialResourceStatus {
    MaterialResourceState state=MaterialResourceState::Unbound;
    std::string diagnostic;
    bool last_good_available=false;
};
inline const char* material_resource_state_label(MaterialResourceState state) {
    switch(state) {
    case MaterialResourceState::Unbound:return "Unbound";
    case MaterialResourceState::Loading:return "Loading";
    case MaterialResourceState::Resolved:return "Resolved";
    case MaterialResourceState::MaterialMissing:return "Material Missing";
    case MaterialResourceState::TextureMissing:return "Texture Missing";
    case MaterialResourceState::ParseFailed:return "Parse Failed";
    case MaterialResourceState::SaveFailed:return "Save Failed";
    }
    return "Parse Failed";
}
}
