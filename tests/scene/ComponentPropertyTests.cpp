#include "../../src/scene/ComponentProperty.h"

#include <iostream>
#include <type_traits>

namespace {

bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}

} // namespace

int main() {
    using namespace sentwin::scene;
    bool passed = true;

    static_assert(!std::is_pointer_v<ComponentPropertyValue>);
    static_assert(kComponentPropertySchemaVersion == 1);
    static_assert(
        static_cast<std::uint32_t>(
            ComponentPropertyId::CameraFieldOfViewDegrees) == 0x00040001);

    passed &= require(
        component_property_values_equal(
            ComponentPropertyValue{100000.0f},
            ComponentPropertyValue{100000.5f}),
        "Relative floating-point tolerance was not applied");
    passed &= require(
        !component_property_values_equal(
            ComponentPropertyValue{glm::vec3(1.0f)},
            ComponentPropertyValue{glm::vec3(1.0f, 1.01f, 1.0f)}),
        "Different vectors compared equal");
    passed &= require(
        !component_property_values_equal(
            ComponentPropertyValue{std::int32_t{1}},
            ComponentPropertyValue{std::uint32_t{1}}),
        "Different numeric types were confused");

    const ComponentAssetUuid mesh{
        ComponentAssetReferenceKind::Mesh, "shared-uuid"};
    const ComponentAssetUuid model{
        ComponentAssetReferenceKind::Model, "shared-uuid"};
    passed &= require(
        !component_property_values_equal(
            ComponentPropertyValue{mesh}, ComponentPropertyValue{model}),
        "Asset UUID kinds were confused");
    passed &= require(
        component_property_value_type(ComponentPropertyValue{mesh}) ==
            ComponentPropertyValueType::AssetUuid,
        "Asset UUID value type query failed");
    passed &= require(
        component_property_value_debug_string(ComponentPropertyValue{mesh}) ==
            "MeshUuid(shared-uuid)",
        "Asset UUID debug string lost its reference kind");

    const ComponentPropertyEnumValue first{
        ComponentPropertyEnumType::Invalid, 7};
    const ComponentPropertyEnumValue second{
        static_cast<ComponentPropertyEnumType>(1), 7};
    passed &= require(
        !component_property_values_equal(
            ComponentPropertyValue{first}, ComponentPropertyValue{second}),
        "Enum type identity was ignored");

    return passed ? 0 : 1;
}
