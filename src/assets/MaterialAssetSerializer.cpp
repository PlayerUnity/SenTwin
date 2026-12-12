#include "MaterialAssetSerializer.h"
#include "../core/Utf8Path.h"

#include <nlohmann/json.hpp>

#include <array>
#include <algorithm>
#include <fstream>
#include <sstream>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cerrno>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/syscall.h>
#include <linux/fs.h>
#endif
#endif

namespace {

void set_error(std::string* error, const std::string& message) {
    if (error) {
        *error = message;
    }
}

nlohmann::json vec3_to_json(const glm::vec3& value) {
    return nlohmann::json::array({value.x, value.y, value.z});
}

bool read_vec3(
    const nlohmann::json& object,
    const char* field_name,
    glm::vec3& value,
    std::string* error) {
    if (!object.contains(field_name) || !object[field_name].is_array() || object[field_name].size() != 3) {
        set_error(error, std::string("Material field '") + field_name + "' must be a three-number array");
        return false;
    }

    const nlohmann::json& array = object[field_name];
    for (const auto& component : array) {
        if (!component.is_number()) {
            set_error(error, std::string("Material field '") + field_name + "' must contain only numbers");
            return false;
        }
    }

    value = glm::vec3{
        array[0].get<float>(),
        array[1].get<float>(),
        array[2].get<float>()};
    return true;
}

bool read_float(
    const nlohmann::json& object,
    const char* field_name,
    float& value,
    std::string* error) {
    if (!object.contains(field_name) || !object[field_name].is_number()) {
        set_error(error, std::string("Material field '") + field_name + "' must be a number");
        return false;
    }

    value = object[field_name].get<float>();
    return true;
}

bool read_string(
    const nlohmann::json& object,
    const char* field_name,
    std::string& value,
    std::string* error) {
    if (!object.contains(field_name) || !object[field_name].is_string()) {
        set_error(error, std::string("Material field '") + field_name + "' must be a string");
        return false;
    }

    value = object[field_name].get<std::string>();
    return true;
}

} // namespace

namespace MaterialAssetSerializer {

bool validate(const MaterialAsset& asset, std::string* error) {
    if (!std::isfinite(asset.normal_scale) || asset.normal_scale < 0 ||
        !std::isfinite(asset.occlusion_strength) || asset.occlusion_strength < 0 || asset.occlusion_strength > 1) {
        set_error(error,"Normal Strength must be finite and non-negative; AO Strength must be in [0,1]");
        return false;
    }
    for(float channel:{asset.emissive_color.r,asset.emissive_color.g,asset.emissive_color.b,asset.emissive_intensity})
        if(!std::isfinite(channel)||channel<0||channel>65504) {set_error(error,"Emissive factors must be finite in [0,65504]");return false;}
    if(glm::any(glm::greaterThan(asset.emissive_color*asset.emissive_intensity,glm::vec3(65504)))) {
        set_error(error,"Emissive radiance exceeds RGBA16F range");return false;
    }
    if (asset.handle.uuid.empty()) {
        set_error(error, "Material asset uuid cannot be empty");
        return false;
    }

    if (asset.name.empty()) {
        set_error(error, "Material asset name cannot be empty");
        return false;
    }
    for (float channel : {asset.material.base_color.r, asset.material.base_color.g, asset.material.base_color.b})
        if (!std::isfinite(channel)) {
            set_error(error, "Material base color must be finite");
            return false;
        }
    if (!std::isfinite(asset.material.roughness) || !std::isfinite(asset.material.metallic) ||
        asset.material.roughness < 0 || asset.material.roughness > 1 ||
        asset.material.metallic < 0 || asset.material.metallic > 1) {
        set_error(error, "Material metallic and roughness must be finite and in [0,1]");
        return false;
    }
    if (!std::isfinite(asset.opacity) || asset.opacity<0 || asset.opacity>1 ||
        !std::isfinite(asset.alpha_cutoff) || asset.alpha_cutoff<0 || asset.alpha_cutoff>1 ||
        static_cast<unsigned>(asset.alpha_mode)>static_cast<unsigned>(sentwin::assets::AlphaMode::Blend)) {
        set_error(error,"Invalid Material alpha configuration");return false;
    }
    std::vector<unsigned> semantics;
    for(const auto& binding:asset.textures) {
        const auto semantic=static_cast<unsigned>(binding.semantic);
        if(semantic>static_cast<unsigned>(sentwin::assets::MaterialTextureSemantic::Emissive) ||
            std::find(semantics.begin(),semantics.end(),semantic)!=semantics.end() || !binding.validate(error)) {
            if(error && error->empty())*error="Invalid/duplicate Material texture semantic";
            return false;
        }
        semantics.push_back(semantic);
        if(binding.texcoord_set>1 || binding.strength!=1 || !(binding.channels==sentwin::assets::TextureChannelMapping{})) {
            set_error(error,"Authored Material Shader supports UV0/UV1, unit strength and fixed channels only");return false;
        }
        for(auto channel:{binding.channels.red,binding.channels.green,binding.channels.blue,binding.channels.alpha})
            if(static_cast<unsigned>(channel)>static_cast<unsigned>(sentwin::assets::TextureComponent::Alpha)) {
                set_error(error,"Invalid Material channel mapping");return false;
            }
    }
    using Semantic=sentwin::assets::MaterialTextureSemantic;
    const auto has=[&](Semantic semantic){return std::find(semantics.begin(),semantics.end(),static_cast<unsigned>(semantic))!=semantics.end();};
    if(has(Semantic::MetallicRoughness) && (has(Semantic::Metallic)||has(Semantic::Roughness))) {
        set_error(error,"Packed and separate metallic/roughness bindings cannot coexist");return false;
    }
    try {
        // nlohmann's strict writer checks UTF-8, including names and legacy slots.
        (void)nlohmann::json({asset.handle.uuid, asset.name, asset.material.texture_slot}).dump();
        for(const auto& binding:asset.textures)(void)nlohmann::json(binding.texture_ref.uuid).dump();
    } catch (const nlohmann::json::exception& exception) {
        set_error(error, exception.what()); return false;
    }
    return true;
}

bool same_content(const MaterialAsset& a, const MaterialAsset& b) noexcept {
    return a.handle.uuid == b.handle.uuid && a.name == b.name &&
        a.material.base_color == b.material.base_color && a.material.metallic == b.material.metallic &&
        a.material.roughness == b.material.roughness && a.material.texture_slot == b.material.texture_slot &&
        a.opacity==b.opacity && a.alpha_mode==b.alpha_mode && a.alpha_cutoff==b.alpha_cutoff &&
        a.double_sided==b.double_sided && a.use_vertex_colors==b.use_vertex_colors && a.textures==b.textures &&
        a.emissive_color==b.emissive_color && a.emissive_intensity==b.emissive_intensity &&
        a.normal_scale==b.normal_scale && a.occlusion_strength==b.occlusion_strength;
}

static bool load_stream(std::istream&,MaterialAsset&,std::string*);
static bool read_edit_bytes(const std::filesystem::path& path, std::string& bytes, std::string* error) {
    std::ifstream input(path,std::ios::binary);
    if(!input){set_error(error,"Cannot read Material edit source: "+path.string());return false;}
    std::array<char,8192> buffer;
    bytes.clear();
    while(input.read(buffer.data(),buffer.size()) || input.gcount()) {
        const auto n=static_cast<size_t>(input.gcount());
        if(n>kEditSourceLimit-bytes.size()){set_error(error,"Material exceeds the 1 MiB edit source limit");return false;}
        bytes.append(buffer.data(),n);
    }
    if(input.bad()||!input.eof()){set_error(error,"Cannot read all Material source bytes");return false;}
    return true;
}

static SaveResult save_impl(const MaterialAsset& asset, const std::filesystem::path& path, SaveMode mode,
    const std::string_view* expected, size_t limit, std::string* updated) {
    const auto fail = [&](SaveStatus status, std::string diagnostic) { return SaveResult{status, path, std::move(diagnostic)}; };
    std::string validation;
    if (!validate(asset, &validation)) return fail(SaveStatus::InvalidData, validation);
    if (path.empty() || path.filename().empty()) return fail(SaveStatus::InvalidPath, "Material path is empty");
    std::filesystem::path temporary;
    const auto cleanup = [&] { if (!temporary.empty()) { std::error_code ec; std::filesystem::remove(temporary, ec); } };
    try {
    if(expected) {
        MaterialAsset current;std::string bytes;
        if(!read_edit_bytes(path,bytes,&validation)) {
            std::error_code ec;
            const bool missing=!std::filesystem::exists(path,ec)&&!ec;
            return fail(missing?SaveStatus::ExternalConflict:SaveStatus::WriteFailed,validation);
        }
        std::istringstream input(bytes);
        if(bytes!=*expected||!load_stream(input,current,&validation)||current.handle!=asset.handle)
            return fail(SaveStatus::ExternalConflict,"Material source version or identity changed; reload before saving. "+validation);
        if(same_content(current,asset)){*updated=std::move(bytes);return {SaveStatus::Success,path,{}};}
    }
    nlohmann::json root = {
        {"asset_type", kAssetType},
        {"format_version", kCurrentFormatVersion},
        {"uuid", asset.handle.uuid},
        {"name", asset.name},
        {"material",
            {
                {"base_color", vec3_to_json(asset.material.base_color)},
                {"roughness", asset.material.roughness},
                {"metallic", asset.material.metallic},
                {"texture_slot", asset.material.texture_slot},
            }},
    };
        auto& content=root["material"];
        content["opacity"]=asset.opacity;content["alpha_mode"]=static_cast<unsigned>(asset.alpha_mode);
        content["alpha_cutoff"]=asset.alpha_cutoff;content["double_sided"]=asset.double_sided;
        content["use_vertex_colors"]=asset.use_vertex_colors;content["textures"]=nlohmann::json::array();
        content["emissive_color"]=vec3_to_json(asset.emissive_color);content["emissive_intensity"]=asset.emissive_intensity;
        content["normal_scale"]=asset.normal_scale;content["occlusion_strength"]=asset.occlusion_strength;
        for(const auto& binding:asset.textures) {
            auto uv=nlohmann::json::array();
            for(int c=0;c<3;++c)for(int r=0;r<3;++r)uv.push_back(binding.uv_transform[c][r]);
            content["textures"].push_back({{"semantic",static_cast<unsigned>(binding.semantic)},
                {"texture_uuid",binding.texture_ref.uuid},{"uv_set",binding.texcoord_set},{"uv_transform",uv},
                {"channels",{static_cast<unsigned>(binding.channels.red),static_cast<unsigned>(binding.channels.green),
                    static_cast<unsigned>(binding.channels.blue),static_cast<unsigned>(binding.channels.alpha)}},{"strength",binding.strength}});
        }

        std::string bytes = root.dump(4) + '\n';
        if(expected && bytes.size()>std::min(limit,kEditSourceLimit))return fail(SaveStatus::InvalidData,"Material save version exceeds the edit history byte budget");
        const auto parent = path.has_parent_path() ? path.parent_path() : std::filesystem::current_path();
        // Preserve the serializer's existing parent-creation behavior. Project
        // creation validates its requested directory before reaching this API.
        std::filesystem::create_directories(parent);
        if (!std::filesystem::is_directory(parent)) return fail(SaveStatus::InvalidPath, "Material parent directory does not exist");
        const auto writable = [](const auto& target) {
            const auto p = std::filesystem::status(target).permissions();
            return (p & (std::filesystem::perms::owner_write | std::filesystem::perms::group_write |
                std::filesystem::perms::others_write)) != std::filesystem::perms::none;
        };
        if (mode == SaveMode::CreateNew && std::filesystem::exists(path))
            return fail(SaveStatus::AlreadyExists, "Material destination already exists");
        if (!writable(parent) || (std::filesystem::exists(path) && !writable(path)))
            return fail(SaveStatus::ReadOnly, "Material file or directory is read-only");
        if (std::filesystem::exists(path)) {
            if (mode == SaveMode::CreateNew) return fail(SaveStatus::AlreadyExists, "Material destination already exists");
            if (!std::filesystem::is_regular_file(path) || std::filesystem::is_symlink(path))
                return fail(SaveStatus::InvalidPath, "Material destination is not a regular file");
        }
        static std::atomic_uint64_t sequence{0};
#ifdef _WIN32
        const auto process = GetCurrentProcessId();
#else
        const auto process = getpid();
#endif
        temporary = path;
        temporary += "." + std::to_string(process) + "." + std::to_string(++sequence) + "." +
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".tmp";
#ifdef _WIN32
        HANDLE output = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
            FILE_ATTRIBUTE_NORMAL, nullptr);
        if (output == INVALID_HANDLE_VALUE) {
            const auto code = GetLastError(); temporary.clear();
            return fail(code == ERROR_ACCESS_DENIED ? SaveStatus::ReadOnly : SaveStatus::WriteFailed,
                "Cannot create Material temporary file (Windows error " + std::to_string(code) + ")");
        }
        DWORD written = 0;
        const bool wrote = bytes.size() <= MAXDWORD && WriteFile(output, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) &&
            written == bytes.size() && FlushFileBuffers(output);
        const auto code = wrote ? ERROR_SUCCESS : GetLastError();
        const bool closed = CloseHandle(output) != FALSE;
        if (!wrote || !closed) { cleanup(); return fail(SaveStatus::WriteFailed,
            "Cannot write Material temporary file (Windows error " + std::to_string(code) + ")"); }
#else
        const int output = ::open(temporary.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0666);
        if (output < 0) { temporary.clear(); return fail(errno == EACCES ? SaveStatus::ReadOnly : SaveStatus::WriteFailed, "Cannot create Material temporary file"); }
        std::size_t offset = 0;
        while (offset < bytes.size()) {
            const auto written = ::write(output, bytes.data() + offset, bytes.size() - offset);
            if (written < 0 && errno == EINTR) continue;
            if (written <= 0) break;
            offset += static_cast<std::size_t>(written);
        }
        const bool wrote = offset == bytes.size() && ::fsync(output) == 0;
        const bool closed = ::close(output) == 0;
        if (!wrote || !closed) { cleanup(); return fail(SaveStatus::WriteFailed, "Cannot write Material temporary file"); }
#endif
        MaterialAsset verified;
        if (!load(temporary, verified, &validation) || verified.handle.uuid != asset.handle.uuid) {
            cleanup(); return fail(SaveStatus::InvalidData, "Temporary Material verification failed: " + validation);
        }
        if(expected) {
            std::string observed;
            if(!read_edit_bytes(path,observed,&validation)||observed!=*expected) {
                cleanup();return fail(SaveStatus::ExternalConflict,"Material source changed before publication. "+validation);
            }
        }
#ifdef _WIN32
        // ReplaceFile can fail after moving the old filename. Request a
        // same-directory recovery name so that path does not lose last-good
        // bytes on such rare OS failures. Never overwrite a new external file
        // when restoring the old filename.
        auto backup=temporary;backup+=".previous";
        const auto published=expected?ReplaceFileW(path.c_str(),temporary.c_str(),backup.c_str(),0,nullptr,nullptr):
            MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH |
                (mode == SaveMode::Replace ? MOVEFILE_REPLACE_EXISTING : 0));
        if (!published) {
            const auto code = GetLastError();
            std::string recovery;
            std::error_code ec;
            if(expected&&std::filesystem::is_regular_file(backup,ec) &&
                !MoveFileExW(backup.c_str(),path.c_str(),MOVEFILE_WRITE_THROUGH))
                recovery=" Last valid source retained at '"+sentwin::core::path_to_utf8(backup)+"'.";
            cleanup();
            return fail(expected && (code==ERROR_FILE_NOT_FOUND || code==ERROR_PATH_NOT_FOUND)?SaveStatus::ExternalConflict:
                code == ERROR_FILE_EXISTS || code == ERROR_ALREADY_EXISTS ? SaveStatus::AlreadyExists : SaveStatus::PublishFailed,
                "Cannot atomically publish Material (Windows error " + std::to_string(code) + ")."+recovery);
        }
        if(expected){std::error_code ec;std::filesystem::remove(backup,ec);}
#else
        if (mode == SaveMode::CreateNew) {
            // Same-filesystem hard-link publication is atomic and cannot replace
            // an intervening creator, unlike exists()+rename().
            if (::link(temporary.c_str(), path.c_str()) != 0) {
                const auto code = errno; cleanup(); return fail(code == EEXIST ? SaveStatus::AlreadyExists : SaveStatus::PublishFailed, "Cannot publish new Material");
            }
            cleanup();
        } else if(expected) {
#ifdef __linux__
            // Unlike rename(), exchange requires both paths to still exist.
            if(::syscall(SYS_renameat2,AT_FDCWD,temporary.c_str(),AT_FDCWD,path.c_str(),RENAME_EXCHANGE)!=0) {
                const auto code=errno;cleanup();return fail(code==ENOENT?SaveStatus::ExternalConflict:SaveStatus::PublishFailed,
                    "Cannot replace existing Material (errno "+std::to_string(code)+")");
            }
            cleanup(); // the former source is now at the temporary path
#else
            cleanup();return fail(SaveStatus::PublishFailed,"Guarded Material replacement is unavailable on this platform");
#endif
        } else std::filesystem::rename(temporary, path);
#endif
        temporary.clear();
        if(expected) {
            std::string observed;
            if(!read_edit_bytes(path,observed,&validation)||observed!=bytes)
                return fail(SaveStatus::ExternalConflict,"Material source changed after publication. "+validation);
            *updated=std::move(bytes);
        }
        return {SaveStatus::Success, path, {}};
    } catch (const std::exception& exception) {
        cleanup(); return fail(SaveStatus::WriteFailed, exception.what());
    }
}

SaveResult save_atomic(const MaterialAsset& asset, const std::filesystem::path& path, SaveMode mode) {
    return save_impl(asset,path,mode,nullptr,0,nullptr);
}
SaveResult save_edit_source(const MaterialAsset& asset,const std::filesystem::path& path,std::string_view expected,
    size_t limit,std::string& updated) {
    return save_impl(asset,path,SaveMode::Replace,&expected,limit,&updated);
}

bool save(const MaterialAsset& asset, const std::filesystem::path& path, std::string* error) {
    const auto result = save_atomic(asset, path);
    if (error) *error = result.diagnostic;
    return result.success();
}

static bool load_stream(std::istream& input, MaterialAsset& asset, std::string* error) {
    try {

    nlohmann::json root;
    try {
        input >> root;
    } catch (const nlohmann::json::exception& exception) {
        set_error(error, std::string("Failed to parse material file: ") + exception.what());
        return false;
    }

    if (!root.is_object()) {
        set_error(error, "Material file root must be a JSON object");
        return false;
    }

    std::string asset_type;
    if (!read_string(root, "asset_type", asset_type, error)) {
        return false;
    }
    if (asset_type != kAssetType && asset_type != kLegacyAssetType &&
        asset_type != kPreBrandingAssetType) {
        set_error(error, "Material asset_type must be Material");
        return false;
    }

    int format_version = 0;
    if (!root.contains("format_version") || !root["format_version"].is_number_integer()) {
        set_error(error, "Material format_version must be an integer");
        return false;
    }
    if (root["format_version"] != 1 && root["format_version"] != 2 &&
        root["format_version"] != 3 && root["format_version"] != kCurrentFormatVersion) {
        set_error(error, "Unsupported material format_version");
        return false;
    }
    format_version = root["format_version"].get<int>();

    MaterialAsset loaded_asset{};
    if (!read_string(root, "uuid", loaded_asset.handle.uuid, error)) {
        return false;
    }
    if (loaded_asset.handle.uuid.empty()) {
        set_error(error, "Material uuid cannot be empty");
        return false;
    }

    if (!read_string(root, "name", loaded_asset.name, error)) {
        return false;
    }
    if (loaded_asset.name.empty()) {
        set_error(error, "Material name cannot be empty");
        return false;
    }

    if (!root.contains("material") || !root["material"].is_object()) {
        set_error(error, "Material file must contain a material object");
        return false;
    }

    const nlohmann::json& material_json = root["material"];
    if (!read_vec3(material_json, "base_color", loaded_asset.material.base_color, error)) {
        return false;
    }
    if (!read_float(material_json, "roughness", loaded_asset.material.roughness, error)) {
        return false;
    }
    if (!read_float(material_json, "metallic", loaded_asset.material.metallic, error)) {
        return false;
    }
    if (!read_string(material_json, "texture_slot", loaded_asset.material.texture_slot, error)) {
        return false;
    }
    loaded_asset.source_version=format_version;
    if(format_version>=2) {
        const auto bounded_integer=[](const nlohmann::json& value,unsigned maximum) {
            if(!value.is_number_integer() || value<0 || value>maximum)throw std::runtime_error("Invalid Material integer field");
            return value.get<unsigned>();
        };
        loaded_asset.opacity=material_json.at("opacity").get<float>();
        const auto alpha=bounded_integer(material_json.at("alpha_mode"),2);
        loaded_asset.alpha_mode=static_cast<sentwin::assets::AlphaMode>(alpha);
        loaded_asset.alpha_cutoff=material_json.at("alpha_cutoff").get<float>();
        loaded_asset.double_sided=material_json.at("double_sided").get<bool>();
        loaded_asset.use_vertex_colors=material_json.at("use_vertex_colors").get<bool>();
        if(!material_json.at("textures").is_array() || material_json.at("textures").size()>7)
            throw std::runtime_error("Invalid Material texture collection");
        for(const auto& value:material_json.at("textures")) {
            sentwin::assets::MaterialTextureBinding binding;
            const auto semantic=bounded_integer(value.at("semantic"),static_cast<unsigned>(sentwin::assets::MaterialTextureSemantic::Emissive));
            binding.semantic=static_cast<sentwin::assets::MaterialTextureSemantic>(semantic);
            binding.texture_ref.uuid=value.at("texture_uuid").get<std::string>();binding.texcoord_set=bounded_integer(value.at("uv_set"),1);
            const auto& uv=value.at("uv_transform");if(!uv.is_array()||uv.size()!=9)throw std::runtime_error("Invalid Material UV matrix");
            for(int c=0;c<3;++c)for(int r=0;r<3;++r)binding.uv_transform[c][r]=uv.at(c*3+r).get<float>();
            const auto& channels=value.at("channels");if(!channels.is_array()||channels.size()!=4)throw std::runtime_error("Invalid Material channels");
            auto channel=[&](int i){return static_cast<sentwin::assets::TextureComponent>(bounded_integer(channels.at(i),5));};
            binding.channels={channel(0),channel(1),channel(2),channel(3)};binding.strength=value.at("strength").get<float>();
            loaded_asset.textures.push_back(std::move(binding));
        }
    }

    if(format_version>=3) {
        if(!read_vec3(material_json,"emissive_color",loaded_asset.emissive_color,error)||
            !read_float(material_json,"emissive_intensity",loaded_asset.emissive_intensity,error))return false;
    } else {
        // v2 sampled an emissive map with implicit white/unit factor.
        loaded_asset.emissive_intensity=material_surface_data(loaded_asset).texture(sentwin::assets::MaterialTextureSemantic::Emissive)?1.f:0.f;
    }
    if(format_version>=4 &&
        (!read_float(material_json,"normal_scale",loaded_asset.normal_scale,error) ||
         !read_float(material_json,"occlusion_strength",loaded_asset.occlusion_strength,error)))return false;
    if (!validate(loaded_asset, error)) return false;
    asset = std::move(loaded_asset);
    return true;
    } catch (const std::exception& exception) {
        set_error(error, exception.what()); return false;
    }
}

bool load(const std::filesystem::path& path, MaterialAsset& asset, std::string* error) {
    std::ifstream input(path);
    if(!input){set_error(error,"Failed to open material file for reading: "+sentwin::core::path_to_utf8(path));return false;}
    return load_stream(input,asset,error);
}
bool load_edit_source(const std::filesystem::path& path,MaterialAsset& asset,std::string& version,std::string* error) {
    std::string bytes;
    if(!read_edit_bytes(path,bytes,error))return false;
    std::istringstream input(bytes);
    if(!load_stream(input,asset,error))return false;
    version=std::move(bytes);return true;
}

} // namespace MaterialAssetSerializer
