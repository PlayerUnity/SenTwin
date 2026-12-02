#pragma once
#include <string_view>

namespace sentwin::core {
enum class EditorAssetIcon { Folder, Texture, Material, Model, File, Scene, Prefab, Script,
    Shader, Audio, Font, Text, Warning, Error, Loading };
struct EditorAssetIconDescriptor { std::string_view name, placeholder; };
constexpr EditorAssetIconDescriptor editor_asset_icon(EditorAssetIcon icon) {
    switch (icon) {
    case EditorAssetIcon::Folder: return {"folder", "Folder"};
    case EditorAssetIcon::Texture: return {"texture", "[T]"};
    case EditorAssetIcon::Material: return {"material", "[M]"};
    case EditorAssetIcon::Model: return {"model_3d", "[3D]"};
    case EditorAssetIcon::Scene: return {"scene", "[S]"};
    case EditorAssetIcon::Prefab: return {"file", "[P]"};
    case EditorAssetIcon::Script: return {"script", "[Script]"};
    case EditorAssetIcon::Shader: return {"shader", "[Shader]"};
    case EditorAssetIcon::Audio: return {"audio", "[Audio]"};
    case EditorAssetIcon::Font: return {"font", "[Font]"};
    case EditorAssetIcon::Text: return {"text", "[Text]"};
    case EditorAssetIcon::Warning: return {"warning", "Warning"};
    case EditorAssetIcon::Error: return {"error", "Failed"};
    case EditorAssetIcon::Loading: return {"loading", "Loading"};
    default: return {"file", "[File]"};
    }
}
// Extensions are normalized by the caller. This is presentation, not asset registration.
constexpr EditorAssetIcon editor_asset_icon_for_extension(std::string_view ext) {
    if (ext == ".cs") return EditorAssetIcon::Script;
    if (ext == ".mat" || ext == ".nmat") return EditorAssetIcon::Material;
    if (ext == ".scene" || ext == ".nscene") return EditorAssetIcon::Scene;
    if (ext == ".prefab" || ext == ".nprefab") return EditorAssetIcon::Prefab;
    if (ext == ".fbx" || ext == ".obj" || ext == ".gltf" || ext == ".glb") return EditorAssetIcon::Model;
    if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".tga" || ext == ".bmp" || ext == ".hdr" || ext == ".texture" || ext == ".ntexture") return EditorAssetIcon::Texture;
    if (ext == ".vert" || ext == ".frag" || ext == ".comp" || ext == ".hlsl") return EditorAssetIcon::Shader;
    if (ext == ".ttf" || ext == ".otf") return EditorAssetIcon::Font;
    if (ext == ".txt" || ext == ".md") return EditorAssetIcon::Text;
    return EditorAssetIcon::File;
}
} // namespace sentwin::core
