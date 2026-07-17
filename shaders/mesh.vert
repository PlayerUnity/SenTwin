#version 450

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_color;
layout(location = 2) in vec3 in_normal;

layout(location = 0) out vec3 v_color;
layout(location = 1) out vec3 v_normal;

layout(binding = 0) uniform UniformBufferObject {
    mat4 view;
    mat4 projection;
    vec4 light_direction;
    vec4 light_color;
} ubo;

layout(push_constant) uniform PushConstantObject {
    mat4 model;
    mat4 normal_matrix;
    vec4 base_color;
} object;

void main() {
    gl_Position = ubo.projection * ubo.view * object.model * vec4(in_position, 1.0);
    v_color = in_color * object.base_color.rgb;
    v_normal = normalize((object.normal_matrix * vec4(in_normal, 0.0)).xyz);
}
