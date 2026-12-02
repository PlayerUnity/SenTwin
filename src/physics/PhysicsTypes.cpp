#include "PhysicsTypes.h"

#include <cmath>

namespace sentwin::physics {

PhysicsResult validate_body_descriptor(
    const PhysicsBodyDescriptor& descriptor) noexcept {
    if (descriptor.layer > kMaximumPhysicsLayer)
        return {PhysicsError::InvalidDescriptor, "Physics layer must be in 0..31"};
    auto finite = [](float v) { return std::isfinite(v); };
    for (float v : descriptor.pose.position) if (!finite(v))
        return {PhysicsError::InvalidDescriptor, "Non-finite body position"};
    float rotation_length = 0.0f;
    for (float v : descriptor.pose.rotation) {
        if (!finite(v)) return {PhysicsError::InvalidDescriptor, "Non-finite body rotation"};
        rotation_length += v * v;
    }
    if (rotation_length < 1e-8f)
        return {PhysicsError::InvalidDescriptor, "Zero body rotation"};
    for (float v : descriptor.velocity.linear) if (!finite(v))
        return {PhysicsError::InvalidDescriptor, "Non-finite linear velocity"};
    for (float v : descriptor.velocity.angular) if (!finite(v))
        return {PhysicsError::InvalidDescriptor, "Non-finite angular velocity"};
    for (float v : descriptor.shape_offset) if (!finite(v))
        return {PhysicsError::InvalidDescriptor, "Non-finite Collider center"};
    if (!finite(descriptor.mass) || descriptor.mass < 0.001f ||
        !finite(descriptor.linear_damping) || descriptor.linear_damping < 0.0f ||
        !finite(descriptor.angular_damping) || descriptor.angular_damping < 0.0f)
        return {PhysicsError::InvalidDescriptor, "Invalid mass or damping"};
    if (!finite(descriptor.friction) || descriptor.friction < 0.0f ||
        descriptor.friction > 1.0f || !finite(descriptor.restitution) ||
        descriptor.restitution < 0.0f || descriptor.restitution > 1.0f ||
        !finite(descriptor.max_linear_velocity) || descriptor.max_linear_velocity <= 0.0f ||
        !finite(descriptor.max_angular_velocity) || descriptor.max_angular_velocity <= 0.0f)
        return {PhysicsError::InvalidDescriptor, "Invalid physical material or velocity limit"};
    if (descriptor.shape == PhysicsShapeType::Box) {
        for (float v : descriptor.box_half_extent) if (!finite(v) || v <= 0.0f)
            return {PhysicsError::InvalidDescriptor, "Box half extents must be positive"};
    } else if (descriptor.shape == PhysicsShapeType::Sphere) {
        if (!finite(descriptor.sphere_radius) || descriptor.sphere_radius <= 0.0f)
            return {PhysicsError::InvalidDescriptor, "Sphere radius must be positive"};
    } else {
        return {PhysicsError::InvalidDescriptor, "Unknown shape type"};
    }
    if (descriptor.motion != PhysicsMotionType::Static &&
        descriptor.motion != PhysicsMotionType::Dynamic &&
        descriptor.motion != PhysicsMotionType::Kinematic)
        return {PhysicsError::InvalidDescriptor, "Unknown motion type"};
    return {};
}

} // namespace sentwin::physics
