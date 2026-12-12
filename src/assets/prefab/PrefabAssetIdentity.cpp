#include "PrefabAssetIdentity.h"
#include "ModelPrefabVariantJson.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace sentwin::assets {
namespace {
bool fail(std::string* error, const std::string& message) {
    if (error) *error = message;
    return false;
}
}

bool read_prefab_asset_identity(const std::filesystem::path& path,
    std::string& uuid, std::string* error) {
    uuid.clear();
    try {
        if (path.extension() != ".prefab" && path.extension() != ".nprefab")
            return fail(error, "Prefab extension must be .prefab");
        if (std::filesystem::file_size(path) > 64ull * 1024 * 1024)
            return fail(error, "Prefab file exceeds 64 MiB");
        std::ifstream file(path, std::ios::binary);
        if (!file) return fail(error, "Cannot open Prefab file");
        nlohmann::json root;
        file >> root;
        if (is_model_prefab_variant_document(root)) {
            uuid = read_model_prefab_variant(root).asset.uuid;
            return true;
        }
        if (!root.is_object() ||
            (root.at("asset_type") != "Prefab" && root.at("asset_type") != "SenTwin.Prefab" &&
             root.at("asset_type") != "\x4e\x65\x78\x75\x73.Prefab") ||
            !root.at("format_version").is_number_unsigned() ||
            (root.at("format_version") != 1 && root.at("format_version") != 3) ||
            !root.at("asset_uuid").is_string() ||
            !root.at("root_node_id").is_string() ||
            !root.at("nodes").is_array() ||
            !root.at("object_references").is_array())
            return fail(error, "Invalid or unsupported Prefab envelope");
        if ((root.at("format_version") == 3) != root.contains("nested_models") ||
            (root.contains("nested_models") && (!root["nested_models"].is_array() || root["nested_models"].empty())))
            return fail(error, "Invalid nested Prefab envelope");
        const std::string candidate_uuid = root.at("asset_uuid").get<std::string>();
        const std::string root_id = root.at("root_node_id").get<std::string>();
        if (candidate_uuid.empty() || candidate_uuid.size() > 256 ||
            std::any_of(candidate_uuid.begin(), candidate_uuid.end(), [](unsigned char ch) {
                return std::iscntrl(ch) || std::isspace(ch) || ch == '/' || ch == '\\';
            }) || root_id.empty())
            return fail(error, "Prefab AssetUuid or root node is empty");
        struct Node { std::string parent; std::size_t index; };
        std::unordered_map<std::string, Node> nodes;
        std::unordered_map<std::string, std::vector<std::size_t>> siblings;
        std::size_t roots = 0;
        for (const auto& item : root.at("nodes")) {
            if (!item.is_object() || !item.at("id").is_string() ||
                !item.at("parent_id").is_string() ||
                !item.at("sibling_index").is_number_unsigned() ||
                !item.at("name").is_string() ||
                !item.at("active").is_boolean() ||
                !item.at("components").is_array())
                return fail(error, "Damaged Prefab node table");
            const std::string id = item.at("id").get<std::string>();
            const std::string parent = item.at("parent_id").get<std::string>();
            const auto index = item.at("sibling_index").get<std::size_t>();
            if (id.empty() || !nodes.emplace(id, Node{parent, index}).second)
                return fail(error, "Empty or duplicate PrefabNodeId");
            if (parent.empty()) {
                ++roots;
                if (id != root_id || index != 0)
                    return fail(error, "Invalid Prefab root");
            } else siblings[parent].push_back(index);
        }
        if (roots != 1) return fail(error, "Prefab must have one root");
        for (const auto& [id, node] : nodes) {
            std::unordered_set<std::string> seen;
            std::string current = id;
            while (current != root_id) {
                if (!seen.insert(current).second)
                    return fail(error, "Cyclic Prefab hierarchy");
                const auto found = nodes.find(current);
                if (found == nodes.end() || found->second.parent.empty())
                    return fail(error, "Missing Prefab parent");
                current = found->second.parent;
            }
        }
        for (auto& [parent, indices] : siblings) {
            (void)parent;
            std::sort(indices.begin(), indices.end());
            for (std::size_t index = 0; index < indices.size(); ++index)
                if (indices[index] != index)
                    return fail(error, "Invalid Prefab sibling order");
        }
        uuid = candidate_uuid;
        return true;
    } catch (const std::exception& exception) {
        return fail(error, std::string("Invalid Prefab file: ") + exception.what());
    }
}

} // namespace sentwin::assets
