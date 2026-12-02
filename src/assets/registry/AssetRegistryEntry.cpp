#include "AssetRegistryEntry.h"

#include <algorithm>
#include <cctype>

namespace {

void set_error(std::string* error, const std::string& message) {
    if (error) {
        *error = message;
    }
}

std::string normalized_extension(std::string_view extension) {
    std::string value(extension);
    if (!value.empty() && value.front() != '.') {
        value.insert(value.begin(), '.');
    }
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return value;
}

} // namespace

namespace sentwin::assets {

bool AssetRegistryEntry::validate(std::string* error) const {
    if (!handle.valid()) {
        set_error(error, "AssetRegistryEntry UUID cannot be empty");
        return false;
    }
    if (is_reserved_asset_uuid(handle.uuid)) {
        set_error(error, "AssetRegistryEntry UUID '" + handle.uuid +
            "' is reserved for a built-in engine asset");
        return false;
    }
    if (type == AssetType::Unknown) {
        set_error(error, "AssetRegistryEntry type cannot be Unknown");
        return false;
    }
    if (relative_path.empty()) {
        set_error(error, "AssetRegistryEntry path cannot be empty");
        return false;
    }
    if (relative_path.is_absolute() || relative_path.has_root_path()) {
        set_error(error, "AssetRegistryEntry path must be relative to the project asset root");
        return false;
    }

    const std::filesystem::path normalized = relative_path.lexically_normal();
    for (const std::filesystem::path& component : normalized) {
        if (component == "..") {
            set_error(error, "AssetRegistryEntry path cannot escape the project asset root");
            return false;
        }
    }
    if (asset_type_from_extension(normalized.extension().string()) != type) {
        set_error(error, "AssetRegistryEntry type does not match its file extension");
        return false;
    }
    return true;
}

const char* asset_type_name(AssetType type) {
    switch (type) {
    case AssetType::Material: return "Material";
    case AssetType::Model: return "Model";
    case AssetType::Mesh: return "Mesh";
    case AssetType::Texture: return "Texture";
    case AssetType::Skeleton: return "Skeleton";
    case AssetType::Animation: return "Animation";
    case AssetType::Scene: return "Scene";
    case AssetType::Prefab: return "Prefab";
    case AssetType::CSharpScript: return "CSharpScript";
    case AssetType::ScriptAssembly: return "ScriptAssembly";
    case AssetType::InputAction: return "InputAction";
    case AssetType::Font: return "Font";
    case AssetType::Environment: return "Environment";
    case AssetType::Unknown: return "Unknown";
    }
    return "Unknown";
}

AssetType asset_type_from_extension(std::string_view extension) {
    const std::string value = normalized_extension(extension);
    if (value == ".mat" || value == ".material" || value == ".nmat" ||
        value == ".nmaterial") return AssetType::Material;
    if (value == ".model" || value == ".nmodel") return AssetType::Model;
    if (value == ".mesh" || value == ".nmesh") return AssetType::Mesh;
    if (value == ".texture" || value == ".ntexture") return AssetType::Texture;
    if (value == ".environment") return AssetType::Environment;
    if (value == ".png" || value == ".jpg" || value == ".jpeg" ||
        value == ".tga" || value == ".bmp" || value == ".hdr") return AssetType::Texture;
    if (value == ".skeleton" || value == ".nskeleton") return AssetType::Skeleton;
    if (value == ".animation" || value == ".nanimation") return AssetType::Animation;
    if (value == ".scene" || value == ".nscene") return AssetType::Scene;
    if (value == ".prefab" || value == ".nprefab") return AssetType::Prefab;
    if (value == ".cs") return AssetType::CSharpScript;
    if (value == ".dll") return AssetType::ScriptAssembly;
    if (value == ".input" || value == ".ninput") return AssetType::InputAction;
    if (value == ".ttf" || value == ".otf") return AssetType::Font;
    return AssetType::Unknown;
}

bool is_reserved_asset_uuid(std::string_view uuid) {
    return uuid == "material:default" || uuid == "material:missing" || uuid.starts_with("mesh:primitive:");
}

} // namespace sentwin::assets
