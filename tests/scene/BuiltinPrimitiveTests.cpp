#include "../../src/PrimitiveMeshFactory.h"
#include "../../src/core/Log.h"
#include "../../src/scene/MeshRendererComponent.h"
#include "../../src/scene/Scene.h"

#include <cmath>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

int main() {
    Log::init(std::filesystem::temp_directory_path() /
        "SenTwinBuiltinPrimitiveTestLogs");
    bool passed = true;
    Scene scene;
    scene.create_empty_scene();
    std::vector<std::pair<GameObjectId, std::string>> created;
    for (const auto& [type, uuid] : {
             std::pair{PrimitiveMeshType::Cube, "mesh:primitive:cube"},
             std::pair{PrimitiveMeshType::Sphere, "mesh:primitive:sphere"},
             std::pair{PrimitiveMeshType::Capsule, "mesh:primitive:capsule"},
             std::pair{PrimitiveMeshType::Cylinder, "mesh:primitive:cylinder"},
             std::pair{PrimitiveMeshType::Plane, "mesh:primitive:plane"},
             std::pair{PrimitiveMeshType::Quad, "mesh:primitive:quad"}}) {
        MeshData geometry = PrimitiveMeshFactory::create(type);
        bool valid = !geometry.vertices.empty() &&
            !geometry.indices.empty() && geometry.indices.size() % 3 == 0;
        for (uint16_t index : geometry.indices)
            valid &= index < geometry.vertices.size();
        for (const Vertex& vertex : geometry.vertices)
            for (float value : vertex.position)
                valid &= std::isfinite(value);
        for (size_t index = 0; index + 2 < geometry.indices.size();
             index += 3) {
            const Vertex& a = geometry.vertices[geometry.indices[index]];
            const Vertex& b = geometry.vertices[geometry.indices[index + 1]];
            const Vertex& c = geometry.vertices[geometry.indices[index + 2]];
            const glm::vec3 ab(b.position[0] - a.position[0],
                b.position[1] - a.position[1], b.position[2] - a.position[2]);
            const glm::vec3 ac(c.position[0] - a.position[0],
                c.position[1] - a.position[1], c.position[2] - a.position[2]);
            const glm::vec3 normal(a.normal[0] + b.normal[0] + c.normal[0],
                a.normal[1] + b.normal[1] + c.normal[1],
                a.normal[2] + b.normal[2] + c.normal[2]);
            const glm::vec3 cross = glm::cross(ab, ac);
            if (glm::dot(cross, cross) > 1e-10f)
                valid &= glm::dot(cross, normal) > 0.0f;
        }
        GameObject& object = scene.create_primitive_object(type);
        const auto* renderer = object.component<MeshRendererComponent>();
        valid &= renderer && renderer->mesh().asset &&
            renderer->mesh().handle.uuid == uuid &&
            renderer->mesh().asset->local_bounds().valid();
        if (!valid) {
            std::cerr << "Invalid primitive: " << uuid << '\n';
            passed = false;
        }
        created.emplace_back(object.id(), uuid);
    }

    const auto path = std::filesystem::temp_directory_path() /
        "sentwin-builtin-primitives.scene";
    passed &= scene.save_to_file(path);
    Scene reopened;
    passed &= reopened.load_from_file(path);
    for (const auto& [id, uuid] : created) {
        const GameObject* object = reopened.game_object(id);
        const auto* renderer = object
            ? object->component<MeshRendererComponent>() : nullptr;
        if (!renderer || !renderer->mesh().asset ||
            renderer->mesh().handle.uuid != uuid) {
            std::cerr << "Lost primitive on reload: " << uuid << '\n';
            passed = false;
        }
    }
    std::error_code error;
    std::filesystem::remove(path, error);
    scene.cleanup();
    reopened.cleanup();
    Log::shutdown();
    return passed ? 0 : 1;
}
