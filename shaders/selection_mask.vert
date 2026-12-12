#version 450
layout(location=0) in vec3 position;
layout(location=3) in vec2 texcoord0;
layout(location=4) in vec2 texcoord1;
layout(location=0) out vec2 uv0;
layout(location=1) out vec2 uv1;
layout(location=2) out vec3 world;
// Prefix matches the main mesh.vert camera UBO. Keep the arithmetic sequence
// identical to the main pass: large world coordinates make CPU-combined MVP
// observably different in depth, even for the same mathematical transform.
layout(set=0,binding=0) uniform UniformBufferObject { mat4 view; mat4 projection; } ubo;
layout(push_constant) uniform Selection { mat4 model; vec4 color; vec4 factors; } selected;
void main() {
    vec4 world_position = selected.model * vec4(position, 1.0);
    world = world_position.xyz;
    gl_Position = ubo.projection * ubo.view * world_position;
    uv0 = texcoord0;
    uv1 = texcoord1;
}
