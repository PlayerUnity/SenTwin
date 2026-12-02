#include "../../src/rhi/vulkan/IndexedCommandPreparation.h"
#include <array>
#include <iostream>
using namespace sentwin::rhi::vulkan;
static bool check(bool value, const char* message) {
    if (!value) std::cerr << message << '\n';
    return value;
}
int main() {
    bool ok = true;
    IndexedCommandPreparation prep;
    const VkDrawIndexedIndirectCommand a{21, 2, 7, -3, 4}, b{30, 1, 12, 8, 6};
    auto feed = [&] { prep.begin(3); prep.append(2, a); prep.append(1, b); prep.append(2, b); prep.finish(); };
    feed();
    ok &= check(prep.rebuilt() && prep.order() == std::vector<size_t>({2, 1}), "First encounter order changed");
    ok &= check(prep.range(2).first == 0 && prep.range(2).count == 2 &&
        prep.range(1).first == 2 && same_indexed_command(prep.commands()[1], b), "Flattened ranges incorrect");
    const auto* data = prep.commands().data();
    feed();
    ok &= check(!prep.rebuilt() && prep.changed() == 0 && prep.commands().data() == data,
        "Stable commands rebuilt/reallocated");
    auto changed = a;
    for (int field = 0; field < 5; ++field) {
        changed = a;
        if (field == 0) ++changed.indexCount;
        if (field == 1) ++changed.instanceCount;
        if (field == 2) ++changed.firstIndex;
        if (field == 3) --changed.vertexOffset;
        if (field == 4) ++changed.firstInstance;
        prep.begin(3); prep.append(2, changed); prep.append(1, b); prep.append(2, b); prep.finish();
        ok &= check(!prep.rebuilt() && same_indexed_command(prep.commands()[0], changed),
            "Command field mutation not reflected in persistent flat layout");
    }
    prep.begin(3); prep.append(1, b); prep.finish();
    ok &= check(prep.rebuilt() && prep.order() == std::vector<size_t>({1}) &&
        prep.commands().size() == 1, "Mixed path membership/removal retained stale draws");
    prep.begin(3); prep.finish();
    ok &= check(prep.commands().empty() && prep.order().empty(), "Empty view retained commands");
    feed();
    MappedIndirectCommandUpdates updates;
    updates.reset(3);
    std::array<std::array<VkDrawIndexedIndirectCommand, 32>, 3> mapped{};
    for (size_t slot = 0; slot < 3; ++slot) {
        updates.begin_writable_slot(slot);
        ok &= check(updates.write(slot, 3, prep.commands(), mapped[slot].data()) == 60,
            "Each frame slot needs initial upload");
        ok &= check(updates.write(slot, 3, prep.commands(), mapped[slot].data()) == 0,
            "Stable slot should copy zero bytes");
    }
    updates.begin_writable_slot(0);
    updates.gpu_write(0, 4, 1);
    mapped[0][4].indexCount = 999; // Simulate last submission's compute writer.
    ok &= check(updates.write(0, 3, prep.commands(), mapped[0].data()) == 20 &&
        mapped[0][4].indexCount == b.indexCount, "GPU-written range incorrectly reused CPU shadow");
    updates.begin_writable_slot(1);
    ok &= check(updates.write(1, 3, prep.commands(), mapped[1].data()) == 0,
        "GPU invalidation leaked into another frame slot");
    ok &= check(updates.write(1, 8, prep.commands(), mapped[1].data()) == 60,
        "Shifted view offset reused unrelated data");
    // Reference grouping oracle: variable membership, order, LOD/range and
    // firstInstance changes; no duplicate or missing commands.
    for (uint32_t frame = 0; frame < 200; ++frame) {
        prep.begin(7);
        std::array<std::vector<VkDrawIndexedIndirectCommand>, 7> groups;
        std::vector<size_t> order;
        for (uint32_t i = 0; i < frame % 19; ++i) {
            const size_t group = (i * 3 + frame) % 7;
            VkDrawIndexedIndirectCommand command{3 * (i + 1), 1 + frame % 4,
                frame + i, -int32_t(i), i * 4};
            prep.append(group, command);
            if (groups[group].empty()) order.push_back(group);
            groups[group].push_back(command);
        }
        prep.finish();
        ok &= check(prep.order() == order, "Reference group order mismatch");
        size_t offset = 0;
        for (size_t group : order) {
            ok &= check(prep.range(group).first == offset && prep.range(group).count == groups[group].size(),
                "Reference range mismatch");
            for (const auto& command : groups[group])
                ok &= check(same_indexed_command(command, prep.commands()[offset++]), "Reference command mismatch");
        }
        const size_t slot = frame % 3;
        updates.begin_writable_slot(slot);
        if (frame % 5 == 0) updates.gpu_write(slot, 0, 32);
        updates.write(slot, 0, prep.commands(), mapped[slot].data());
        for (size_t i = 0; i < prep.commands().size(); ++i)
            ok &= check(same_indexed_command(prep.commands()[i], mapped[slot][i]), "Mapped commands differ from reference");
    }
    updates.reset(3); updates.begin_writable_slot(0); feed();
    ok &= check(updates.write(0, 3, prep.commands(), mapped[0].data()) == 60,
        "Buffer recreation retained old validity");
    return ok ? 0 : 1;
}
