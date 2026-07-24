#version 450

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_color;
layout(location = 2) in vec3 in_normal;
layout(location = 3) in vec2 in_texcoord;
layout(location = 4) in vec4 instance_model_0;
layout(location = 5) in vec4 instance_model_1;
layout(location = 6) in vec4 instance_model_2;
layout(location = 7) in vec4 instance_model_3;
layout(location = 8) in vec4 instance_normal_0;
layout(location = 9) in vec4 instance_normal_1;
layout(location = 10) in vec4 instance_normal_2;
layout(location = 11) in vec4 instance_normal_3;
layout(location = 12) in vec4 instance_base_color;
layout(location = 13) in vec4 instance_material_factors;

layout(location = 0) out vec3 v_color;
layout(location = 1) out vec3 v_normal;
layout(location = 2) out vec4 v_base_color;
layout(location = 3) out vec4 v_material_factors;
layout(location = 4) out vec2 v_texcoord;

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
    vec4 material_factors;
} object;

void main() {
    bool instanced = object.material_factors.w >= 8.0;
    mat4 model = instanced
        ? mat4(instance_model_0, instance_model_1, instance_model_2, instance_model_3)
        : object.model;
    mat4 normal_matrix = instanced
        ? mat4(instance_normal_0, instance_normal_1, instance_normal_2, instance_normal_3)
        : object.normal_matrix;
    gl_Position = ubo.projection * ubo.view * model * vec4(in_position, 1.0);
    v_color = in_color;
    v_normal = normalize((normal_matrix * vec4(in_normal, 0.0)).xyz);
    v_base_color = instanced ? instance_base_color : object.base_color;
    v_material_factors = instanced
        ? instance_material_factors
        : object.material_factors;
    v_texcoord = in_texcoord;
}
