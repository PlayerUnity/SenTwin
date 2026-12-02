#include "../../src/rhi/vulkan/InstanceBufferUpdateCache.h"

#include <glm/gtc/matrix_transform.hpp>
#include <array>
#include <iostream>

using namespace sentwin::rhi::vulkan;
struct Instance {
    glm::mat4 model{1.0f}, normal_matrix{1.0f};
    glm::vec4 base_color{1.0f}, material_factors{1.0f};
};
static bool require(bool value, const char* message) {
    if (!value) std::cerr << message << '\n';
    return value;
}
static bool near(const glm::mat4& a, const glm::mat4& b) {
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r)
            if (std::abs(a[c][r] - b[c][r]) > 0.00001f) return false;
    return true;
}
int main() {
    bool ok = true;
    InstanceBufferUpdateCache cache;
    cache.reset(3);
    std::array<Instance, 3> cpu{};
    std::array<uint64_t, 3> versions{};
    for (auto& version : versions) version = cache.new_revision();
    std::array<std::array<Instance, 12>, 3> gpu{};
    auto write = [&](size_t slot, size_t offset, size_t count = 3) {
        return cache.write<Instance>(slot, offset,
            std::span<const Instance>(cpu.data(), count),
            std::span<const uint64_t>(versions.data(), count), gpu[slot].data());
    };
    for (size_t slot = 0; slot < 3; ++slot) {
        cache.begin_writable_slot(slot);
        ok &= require(write(slot, 0) == sizeof(cpu), "Each frame slot needs its own first upload");
        ok &= require(write(slot, 0) == 0, "Static instances must copy zero bytes");
    }
    ok &= require(!update_instance_transform(cpu[0], glm::mat4(1)), "Static matrix must not recompute");
    auto moved = glm::translate(glm::mat4(1), glm::vec3(4, 2, 1));
    ok &= require(update_instance_transform(cpu[1], moved), "Single object move not detected");
    versions[1] = cache.new_revision();
    cache.begin_writable_slot(0);
    ok &= require(write(0, 0) == sizeof(Instance), "Single dirty instance must copy only itself");
    ok &= require(gpu[1][1].model != moved, "Writing slot 0 changed an in-flight slot");
    for (size_t slot = 1; slot < 3; ++slot) {
        cache.begin_writable_slot(slot);
        ok &= require(write(slot, 0) == sizeof(Instance), "Each slot must catch up when safe");
    }
    const auto parent = glm::rotate(glm::mat4(1), 0.6f, glm::vec3(0, 1, 0)) *
        glm::scale(glm::mat4(1), glm::vec3(-2, 3, 4));
    for (size_t i = 0; i < cpu.size(); ++i) {
        auto world = parent * glm::translate(glm::mat4(1), glm::vec3(float(i), 1, 0));
        ok &= require(update_instance_transform(cpu[i], world), "Parent move must update descendants");
        ok &= require(near(cpu[i].normal_matrix, glm::transpose(glm::inverse(world))),
            "Negative/nonuniform scale normal matrix incorrect");
        versions[i] = cache.new_revision();
    }
    cache.begin_writable_slot(0);
    ok &= require(write(0, 0) == sizeof(cpu), "Parent updates must propagate to all affected instances");
    // Scene/Game can have different visible order and different offsets every
    // frame. Revisions follow the values, never batch index or previous view.
    std::swap(cpu[0], cpu[2]);
    std::swap(versions[0], versions[2]);
    ok &= require(write(0, 0) == 2 * sizeof(Instance), "Sorting must update changed firstInstance mappings");
    ok &= require(write(0, 4) == sizeof(cpu), "A different view offset needs initial data");
    auto game = Instance{};
    const std::array<uint64_t, 1> game_version{cache.new_revision()};
    cache.write<Instance>(0, 0, std::span<const Instance>(&game, 1), game_version, gpu[0].data());
    ok &= require(write(0, 0) == sizeof(Instance), "A view overwriting an offset must invalidate its old contents");
    // Delete/Active=false compacts the visible mapping. Undo restores it.
    const auto saved = cpu[0];
    const auto saved_version = versions[0];
    cpu[0] = cpu[1]; versions[0] = versions[1];
    ok &= require(write(0, 0, 1) == sizeof(Instance), "Removal compaction left stale instance identity");
    cpu[0] = saved; versions[0] = saved_version;
    ok &= require(write(0, 0) == sizeof(Instance), "Undo restoration left stale instance identity");
    cache.reset(3);
    cache.begin_writable_slot(0);
    ok &= require(write(0, 0) == sizeof(cpu), "Buffer recreation must invalidate every written revision");
    const auto fresh = cache.new_revision();
    ok &= require(fresh > game_version[0], "Buffer recreation recycled a still-cached CPU revision");
    Instance rebuilt;
    ok &= require(prepare_instance_value(rebuilt, cpu[1].model, &cpu[1]),
        "Unchanged item lost value reuse on layout rebuild");
    ok &= require(near(rebuilt.normal_matrix, cpu[1].normal_matrix),
        "Layout rebuild lost normal matrix");
    rebuilt = Instance{};
    rebuilt.base_color.r = 0.25f;
    ok &= require(!prepare_instance_value(rebuilt, cpu[1].model, &cpu[1]),
        "Material change reused a stale GPU revision");
    rebuilt = Instance{};
    ok &= require(!prepare_instance_value(rebuilt, moved, &cpu[1]),
        "Changed transform reused a stale GPU revision");
    ok &= require(near(rebuilt.normal_matrix, glm::transpose(glm::inverse(moved))),
        "Changed layout item has stale normal matrix");
    // Repeated variable view membership, sorting, spawning, removal and frame
    // slot rotation. Compare every written instance with the uncached values.
    std::array<Instance, 8> population{};
    std::array<uint64_t, 8> ids{};
    for (size_t i = 0; i < population.size(); ++i) {
        update_instance_transform(population[i], glm::translate(glm::mat4(1), glm::vec3(float(i), 0, 0)));
        ids[i] = cache.new_revision();
    }
    for (size_t frame = 0; frame < 150; ++frame) {
        const size_t slot = frame % 3;
        cache.begin_writable_slot(slot);
        const size_t changed = frame % population.size();
        update_instance_transform(population[changed], glm::translate(glm::mat4(1),
            glm::vec3(float(changed), float(frame + 1), 0)));
        ids[changed] = cache.new_revision();
        std::vector<Instance> visible;
        std::vector<uint64_t> visible_ids;
        for (size_t i = 0; i < population.size(); ++i) {
            const size_t index = (frame + i) % population.size();
            if ((index + frame) % 3 == 0) continue;
            visible.push_back(population[index]);
            visible_ids.push_back(ids[index]);
        }
        const size_t offset = frame % 4;
        cache.write<Instance>(slot, offset, visible, visible_ids, gpu[slot].data());
        for (size_t i = 0; i < visible.size(); ++i)
            ok &= require(gpu[slot][offset + i].model == visible[i].model &&
                gpu[slot][offset + i].normal_matrix == visible[i].normal_matrix,
                "Variable visible mapping differs from uncached instance data");
    }
    return ok ? 0 : 1;
}
