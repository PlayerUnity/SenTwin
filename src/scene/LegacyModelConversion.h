#pragma once

#include "PrefabInstantiationService.h"

#include <filesystem>
#include <functional>

namespace sentwin::scene {

struct LegacyModelConversionPlan {
    GameObjectId owner;
    std::string project_uuid;
    std::string scene_uuid;
    std::uint64_t scene_scope = 0;
    std::uint64_t scene_lifetime = 0;
    std::uint64_t scene_content = 0;
    std::uint64_t registry_generation = 0;
    std::uint64_t model_runtime_generation = 0;
    std::uint64_t resource_binding_version = 0;
    std::string artifact_content_hash;
    std::uintmax_t source_size = 0;
    std::filesystem::file_time_type source_write_time;
    std::string source_uuid;
    ModelSnapshot legacy;
    PreparedPrefabInstance generated;
    std::vector<GameObjectId> scene_children;
    std::vector<std::string> scene_child_names;
    ModelMaterialOverrides unmapped_materials;
    std::size_t migrated_materials = 0;
    std::string diagnostic;

    bool ready() const { return diagnostic.empty() && owner.valid() && generated.snapshot.root_id == owner; }
    std::size_t history_bytes() const noexcept;
};

enum class LegacyModelConversionAction { Convert, Restore, ConvertAgain };

class LegacyModelConversion {
public:
    static LegacyModelConversionPlan preview(Scene&, const GameObjectId&);
    static SnapshotResult apply(Scene&, const LegacyModelConversionPlan&, LegacyModelConversionAction,
        const std::function<bool()>& allow_publication = {});
};

} // namespace sentwin::scene
