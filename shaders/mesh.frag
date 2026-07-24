#version 450

layout(location = 0) in vec3 v_color;
layout(location = 1) in vec3 v_normal;
layout(location = 2) in vec4 v_base_color;
layout(location = 3) in vec4 v_material_factors;
layout(location = 4) in vec2 v_texcoord;
layout(location = 0) out vec4 out_color;
layout(set = 1, binding = 0) uniform sampler2D base_color_texture;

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
    vec3 normal = normalize(v_normal);
    int packed_flags = int(v_material_factors.w + 0.5);
    int alpha_mode = packed_flags % 4;
    bool double_sided = (packed_flags % 8) >= 4;
    bool has_base_color_texture = (packed_flags % 32) >= 16;
    if (double_sided && !gl_FrontFacing) {
        normal = -normal;
    }

    vec4 texture_color = has_base_color_texture
        ? texture(base_color_texture, v_texcoord)
        : vec4(1.0);
    float alpha = clamp(v_base_color.a * texture_color.a, 0.0, 1.0);
    if (alpha_mode == 1 && alpha < v_material_factors.z) {
        discard;
    }

    float metallic = clamp(v_material_factors.x, 0.0, 1.0);
    float roughness = clamp(v_material_factors.y, 0.04, 1.0);
    vec3 base_color = v_color * v_base_color.rgb * texture_color.rgb;
    vec3 light_dir = normalize(-ubo.light_direction.xyz);
    float n_dot_l = max(dot(normal, light_dir), 0.0);
    float specular_power = mix(96.0, 2.0, roughness);
    float specular_term = pow(n_dot_l, specular_power);
    vec3 f0 = mix(vec3(0.04), base_color, metallic);
    vec3 diffuse = base_color * (1.0 - metallic) * n_dot_l;
    vec3 specular = f0 * specular_term * (1.0 - roughness * 0.5);
    vec3 ambient = base_color * 0.18;
    vec3 lit_color = ambient + ubo.light_color.rgb * (diffuse + specular);
    out_color = vec4(lit_color, alpha_mode == 2 ? alpha : 1.0);
}
