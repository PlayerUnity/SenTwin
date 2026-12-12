#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace sentwin::test {

inline void write_skin_rig(const std::filesystem::path& source, bool duplicate_bone = false,
    bool bad_weights = false, bool bad_bind = false, bool move_identity = false) {
    using Json = nlohmann::json;
    auto document = Json::parse(R"({
        "asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],
        "nodes":[
            {"name":"Rig","children":[1,3]},
            {"name":"Root joint","children":[2]},
            {"name":"Tip joint","translation":[0,0.5,0]},
            {"name":"Fabric","mesh":0,"skin":0}
        ],
        "buffers":[{"uri":"Rig.bin","byteLength":284}],
        "bufferViews":[
            {"buffer":0,"byteOffset":0,"byteLength":48,"target":34962},
            {"buffer":0,"byteOffset":48,"byteLength":32,"target":34962},
            {"buffer":0,"byteOffset":80,"byteLength":64,"target":34962},
            {"buffer":0,"byteOffset":144,"byteLength":12,"target":34963},
            {"buffer":0,"byteOffset":156,"byteLength":128}
        ],
        "accessors":[
            {"bufferView":0,"componentType":5126,"count":4,"type":"VEC3","min":[-0.6,-0.65,0],"max":[0.6,0.65,0]},
            {"bufferView":1,"componentType":5123,"count":4,"type":"VEC4"},
            {"bufferView":2,"componentType":5126,"count":4,"type":"VEC4"},
            {"bufferView":3,"componentType":5123,"count":6,"type":"SCALAR"},
            {"bufferView":4,"componentType":5126,"count":2,"type":"MAT4"}
        ],
        "skins":[{"skeleton":1,"joints":[1,2],"inverseBindMatrices":4}],
        "meshes":[{"name":"Fabric","primitives":[
            {"attributes":{"POSITION":0,"JOINTS_0":1,"WEIGHTS_0":2},"indices":3,"material":0}
        ]}],
        "materials":[{"name":"Red fabric","doubleSided":true,
            "pbrMetallicRoughness":{"baseColorFactor":[1,0.008,0.008,1],"metallicFactor":0,"roughnessFactor":1},
            "emissiveFactor":[0.6,0.003,0.003]}]
    })");
    if (duplicate_bone) {
        document["nodes"].push_back({{"name", "Tip joint"}});
        document["nodes"][0]["children"].push_back(4);
    }
    if (move_identity) {
        document["nodes"][2]["name"] = "Unproven replacement joint";
        document["nodes"][2]["translation"][0] = 0.25;
    }
    std::filesystem::create_directories(source.parent_path());
    std::ofstream model(source);
    model << document.dump();
    std::ofstream bin(source.parent_path() / "Rig.bin", std::ios::binary);
    const float positions[]{-.6f,-.65f,0, .6f,-.55f,0, .6f,.65f,0, -.6f,.55f,0};
    const uint16_t joints[]{0,0,0,0, 1,0,0,0, 1,0,0,0, 0,0,0,0};
    const float weights[]{bad_weights ? .5f : 1.f,0,0,0, 1,0,0,0, 1,0,0,0, 1,0,0,0};
    const uint16_t indices[]{0,1,2,0,2,3};
    const float bind[]{bad_bind ? 0.f : 1.f,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1,
                       1,0,0,0, 0,1,0,0, 0,0,1,0, move_identity ? -.25f : 0.f,-.5f,0,1};
    const auto append = [&](const auto& data) {
        bin.write(reinterpret_cast<const char*>(data), sizeof data);
    };
    append(positions);
    append(joints);
    append(weights);
    append(indices);
    append(bind);
    if (!bin || !model) throw std::runtime_error("Could not write two-bone glTF fixture");
}

inline void write_animated_rig(const std::filesystem::path& source, float reach = 1.f,
    bool unsupported_sampler = false, bool wrong_joint = false, bool ambiguous_clip = false) {
    using Json = nlohmann::json;
    write_skin_rig(source);
    auto document = Json::parse(std::ifstream(source));
    const float seconds[]{0.f, .15f, .65f, 1.f};
    const float translations[]{0,.5f,0, 0,.5f,0, reach,.5f,0, reach,.5f,0};
    const float rotations[]{0,0,0,1, 0,0,0,1, 0,0,.70710678f,.70710678f, 0,0,.70710678f,.70710678f};
    const float scales[]{1,1,1, 1,1,1, 2,1,1, 2,1,1};
    auto& buffer = document["buffers"][0];
    std::size_t offset = buffer["byteLength"];
    std::ofstream bin(source.parent_path() / "Rig.bin", std::ios::binary | std::ios::app);
    const auto add = [&](const auto& values, const char* type) {
        auto& views = document["bufferViews"];
        auto& accessors = document["accessors"];
        const auto index = accessors.size();
        accessors.push_back({{"bufferView", views.size()}, {"componentType", 5126}, {"count", 4}, {"type", type}});
        views.push_back({{"buffer", 0}, {"byteOffset", offset}, {"byteLength", sizeof values}});
        bin.write(reinterpret_cast<const char*>(values), sizeof values);
        offset += sizeof values;
        return index;
    };
    const auto times = add(seconds, "SCALAR");
    document["accessors"][times]["min"] = {0};
    document["accessors"][times]["max"] = {1};
    const auto positions = add(translations, "VEC3");
    const auto orient = add(rotations, "VEC4");
    const auto scale = add(scales, "VEC3");
    buffer["byteLength"] = offset;
    const auto channel = [&](int sampler, const char* path) {
        return Json{{"sampler", sampler}, {"target", {{"node", wrong_joint ? 3 : 2}, {"path", path}}}};
    };
    Json stretch = {{"name", "Stretch"}, {"samplers", Json::array({{{"input", times}, {"output", positions},
        {"interpolation", unsupported_sampler ? "STEP" : "LINEAR"}}})},
        {"channels", Json::array({channel(0, "translation")})}};
    Json bend = {{"name", "Bend"}, {"extras", {{"persistent_id", "fixture-bend"}}},
        {"samplers", Json::array({{{"input", times}, {"output", orient}}, {{"input", times}, {"output", scale}}})},
        {"channels", Json::array({channel(0, "rotation"), channel(1, "scale")})}};
    document["animations"] = Json::array({stretch, bend});
    if (ambiguous_clip) {
        stretch["name"] = "Indistinguishable Stretch";
        document["animations"].push_back(stretch);
    }
    std::ofstream model(source);
    model << document.dump();
    if (!bin || !model) throw std::runtime_error("Could not write joint animation fixture");
}

} // namespace sentwin::test
