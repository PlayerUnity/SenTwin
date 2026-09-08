#version 450

layout(location = 0) out vec3 v_near_point;
layout(location = 1) out vec3 v_far_point;

layout(set = 0, binding = 0) uniform UniformBufferObject {
    mat4 view;
    mat4 projection;
    vec4 light_direction;
    vec4 light_color;
} ubo;

vec3 unproject(vec2 ndc, float depth) {
    // Match Infernux's reconstruction order explicitly. Keeping projection
    // and view inversion separate avoids rebuilding a combined inverse for
    // every vertex and keeps the ray stable while the camera translates.
    vec4 world = inverse(ubo.view) * inverse(ubo.projection) *
        vec4(ndc, depth, 1.0);
    return world.xyz / world.w;
}

void main() {
    const vec2 positions[3] = vec2[](
        vec2(-1.0, -1.0),
        vec2( 3.0, -1.0),
        vec2(-1.0,  3.0));
    vec2 ndc = positions[gl_VertexIndex];
    v_near_point = unproject(ndc, 0.0);
    v_far_point = unproject(ndc, 1.0);
    gl_Position = vec4(ndc, 0.0, 1.0);
}
