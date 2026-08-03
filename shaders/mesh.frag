#version 450

layout(location = 0) in vec3 v_color;
layout(location = 1) in vec3 v_normal;
layout(location = 2) in vec4 v_base_color;
layout(location = 3) in vec4 v_material_factors;
layout(location = 4) in vec2 v_texcoord0;
layout(location = 5) in vec2 v_texcoord1;
layout(location = 6) in vec3 v_world_position;
layout(location = 0) out vec4 out_color;
layout(set = 1, binding = 0) uniform sampler2D base_color_texture;
layout(set = 1, binding = 1) uniform sampler2D normal_texture;
layout(set = 1, binding = 2) uniform sampler2D metallic_texture;
layout(set = 1, binding = 3) uniform sampler2D roughness_texture;
layout(set = 1, binding = 4) uniform sampler2D occlusion_texture;
layout(set = 1, binding = 5) uniform sampler2D emissive_texture;
layout(std140, set = 1, binding = 6) uniform MaterialUvData {
    mat4 transforms[6];
    uvec4 texcoord_sets_0;
    uvec4 texcoord_sets_1;
} material_uv;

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

vec2 texture_uv(int semantic) {
    uint texcoord_set = semantic < 4
        ? material_uv.texcoord_sets_0[semantic]
        : material_uv.texcoord_sets_1[semantic - 4];
    vec2 source = texcoord_set == 1u
        ? v_texcoord1 : v_texcoord0;
    return (mat3(material_uv.transforms[semantic]) *
        vec3(source, 1.0)).xy;
}

void main() {
    vec3 normal = normalize(v_normal);
    int packed_flags = int(v_material_factors.w + 0.5);
    int alpha_mode = packed_flags % 4;
    bool double_sided = (packed_flags % 8) >= 4;
    bool has_base_color_texture = (packed_flags % 32) >= 16;
    bool has_normal_texture = (packed_flags % 64) >= 32;
    bool has_metallic_texture = (packed_flags % 128) >= 64;
    bool has_roughness_texture = (packed_flags % 256) >= 128;
    bool has_occlusion_texture = (packed_flags % 512) >= 256;
    bool has_emissive_texture = (packed_flags % 1024) >= 512;
    bool packed_metallic_roughness = (packed_flags % 2048) >= 1024;
    vec2 base_color_uv = texture_uv(0);
    vec2 normal_uv = texture_uv(1);
    vec2 metallic_uv = texture_uv(2);
    vec2 roughness_uv = texture_uv(3);
    vec2 occlusion_uv = texture_uv(4);
    vec2 emissive_uv = texture_uv(5);
    if (double_sided && !gl_FrontFacing) {
        normal = -normal;
    }
    if (has_normal_texture) {
        vec3 position_dx = dFdx(v_world_position);
        vec3 position_dy = dFdy(v_world_position);
        vec2 uv_dx = dFdx(normal_uv);
        vec2 uv_dy = dFdy(normal_uv);
        float determinant = uv_dx.x * uv_dy.y - uv_dx.y * uv_dy.x;
        if (abs(determinant) > 1e-8) {
            vec3 tangent = normalize(
                position_dx * uv_dy.y - position_dy * uv_dx.y);
            tangent = normalize(tangent - normal * dot(normal, tangent));
            vec3 bitangent = normalize(cross(normal, tangent)) *
                (determinant < 0.0 ? -1.0 : 1.0);
            vec3 tangent_normal =
                texture(normal_texture, normal_uv).xyz * 2.0 - 1.0;
            normal = normalize(
                mat3(tangent, bitangent, normal) * tangent_normal);
        }
    }

    vec4 texture_color = has_base_color_texture
        ? texture(base_color_texture, base_color_uv)
        : vec4(1.0);
    float alpha = clamp(v_base_color.a * texture_color.a, 0.0, 1.0);
    if (alpha_mode == 1 && alpha < v_material_factors.z) {
        discard;
    }

    vec4 metallic_sample = texture(metallic_texture, metallic_uv);
    vec4 roughness_sample = texture(roughness_texture, roughness_uv);
    float sampled_metallic = packed_metallic_roughness
        ? metallic_sample.b : metallic_sample.r;
    float sampled_roughness = packed_metallic_roughness
        ? roughness_sample.g : roughness_sample.r;
    float metallic = clamp(
        v_material_factors.x *
            (has_metallic_texture ? sampled_metallic : 1.0),
        0.0, 1.0);
    float roughness = clamp(
        v_material_factors.y *
            (has_roughness_texture ? sampled_roughness : 1.0),
        0.04, 1.0);
    float occlusion = has_occlusion_texture
        ? texture(occlusion_texture, occlusion_uv).r : 1.0;
    vec3 emissive = has_emissive_texture
        ? texture(emissive_texture, emissive_uv).rgb : vec3(0.0);
    vec3 base_color = v_color * v_base_color.rgb * texture_color.rgb;
    vec3 light_dir = normalize(-ubo.light_direction.xyz);
    float n_dot_l = max(dot(normal, light_dir), 0.0);
    float specular_power = mix(96.0, 2.0, roughness);
    float specular_term = pow(n_dot_l, specular_power);
    vec3 f0 = mix(vec3(0.04), base_color, metallic);
    vec3 diffuse = base_color * (1.0 - metallic) * n_dot_l;
    vec3 specular = f0 * specular_term * (1.0 - roughness * 0.5);
    vec3 ambient = base_color * 0.18 * occlusion;
    vec3 lit_color =
        ambient + ubo.light_color.rgb * (diffuse + specular) + emissive;
    out_color = vec4(lit_color, alpha_mode == 2 ? alpha : 1.0);
}
