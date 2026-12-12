#include "normal_surface.glsl"

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_color;
layout(location = 2) in vec3 in_normal;
layout(location = 3) in vec2 in_texcoord0;
layout(location = 4) in vec2 in_texcoord1;
#ifdef SENTWIN_SKINNED
layout(location = 5) in uvec4 in_joints;
layout(location = 6) in vec4 in_weights;
layout(set = 2, binding = 0, std430) readonly buffer SkinPalettes { mat4 matrices[]; } skin_palettes;
#else
layout(location = 5) in vec4 instance_model_0;
layout(location = 6) in vec4 instance_model_1;
layout(location = 7) in vec4 instance_model_2;
layout(location = 8) in vec4 instance_model_3;
layout(location = 9) in vec4 instance_normal_0;
layout(location = 10) in vec4 instance_normal_1;
layout(location = 11) in vec4 instance_normal_2;
layout(location = 12) in vec4 instance_normal_3;
layout(location = 13) in vec4 instance_base_color;
layout(location = 14) in vec4 instance_material_factors;
#endif

layout(location = 0) out vec3 v_color;
layout(location = 1) out vec3 v_normal;
layout(location = 2) out vec4 v_base_color;
layout(location = 3) out vec4 v_material_factors;
layout(location = 4) out vec2 v_texcoord0;
layout(location = 5) out vec2 v_texcoord1;
layout(location = 6) out vec3 v_world_position;
layout(location = 7) flat out float v_transform_parity;

layout(binding = 0) uniform UniformBufferObject {
    mat4 view;
    mat4 projection;
    vec4 light_direction;
    vec4 light_color;
    mat4 world_to_shadow;
    vec4 shadow_light_direction;
    vec4 shadow_parameters;
    vec4 shadow_state;
    vec4 camera_position;
} ubo;

layout(push_constant) uniform PushConstantObject {
    mat4 model;
    mat4 normal_matrix;
    vec4 base_color;
    vec4 material_factors;
} object;

void main() {
#ifdef SENTWIN_SKINNED
    uint base = uint(object.normal_matrix[3][3]);
    mat4 skin = in_weights.x * skin_palettes.matrices[base + in_joints.x]
              + in_weights.y * skin_palettes.matrices[base + in_joints.y]
              + in_weights.z * skin_palettes.matrices[base + in_joints.z]
              + in_weights.w * skin_palettes.matrices[base + in_joints.w];
    mat4 model = object.model * skin;
    mat3 basis = mat3(model);
    mat4 normal_matrix = abs(determinant(basis)) > 1e-8
        ? mat4(transpose(inverse(basis))) : object.normal_matrix;
#else
    int object_flags = int(object.material_factors.w + 0.5);
    bool instanced = (object_flags % 16) >= 8;
    mat4 model = instanced
        ? mat4(instance_model_0, instance_model_1, instance_model_2, instance_model_3)
        : object.model;
    mat4 normal_matrix = instanced
        ? mat4(instance_normal_0, instance_normal_1, instance_normal_2, instance_normal_3)
        : object.normal_matrix;
#endif
    vec4 world_position = model * vec4(in_position, 1.0);
    gl_Position = ubo.projection * ubo.view * world_position;
    v_color = in_color;
    v_normal = sentwin_safe_normalize((normal_matrix * vec4(in_normal, 0.0)).xyz, vec3(0.0));
    v_transform_parity = sentwin_transform_parity(mat3(model));
#ifdef SENTWIN_SKINNED
    v_base_color = object.base_color;
    v_material_factors = object.material_factors;
#else
    v_base_color = instanced ? instance_base_color : object.base_color;
    v_material_factors = instanced
        ? instance_material_factors
        : object.material_factors;
#endif
    v_texcoord0 = in_texcoord0;
    v_texcoord1 = in_texcoord1;
    v_world_position = world_position.xyz;
}
