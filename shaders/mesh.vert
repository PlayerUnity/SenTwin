#version 450

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_color;

layout(location = 0) out vec3 v_color;

layout(binding = 0) uniform UniformBufferObject {
    mat4 view;
    mat4 projection;
} ubo;

layout(push_constant) uniform PushConstantObject {
    mat4 model;
} object;

void main() {
    gl_Position = ubo.projection * ubo.view * object.model * vec4(in_position, 1.0);
    v_color = in_color;
}
