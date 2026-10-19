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
layout(set = 0, binding = 1) uniform sampler2DShadow directional_shadow_map;
layout(set = 0, binding = 2) uniform sampler2D directional_shadow_depth;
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
    mat4 world_to_shadow;
    vec4 shadow_light_direction;
    vec4 shadow_parameters;
    vec4 shadow_state;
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

float directional_shadow(vec3 world_position, vec3 world_normal,
                         float n_dot_l) {
    if (ubo.shadow_state.y < 0.5 || ubo.shadow_state.w < 0.5 ||
        n_dot_l <= 0.0)
        return 1.0;
    // NormalBias is measured in world units. Grazing receivers receive more
    // offset, while the clamp avoids extreme Peter Panning at parallel angles.
    float normal_offset = ubo.shadow_parameters.z *
        clamp(1.0 - n_dot_l, 0.0, 1.0);
    vec4 coordinate = ubo.world_to_shadow *
        vec4(world_position + world_normal * normal_offset, 1.0);
    if (abs(coordinate.w) < 1e-7) return 1.0;
    vec3 projected = coordinate.xyz / coordinate.w;
    if (projected.x < 0.0 || projected.x > 1.0 ||
        projected.y < 0.0 || projected.y > 1.0 ||
        projected.z < 0.0 || projected.z > 1.0)
        return 1.0;
    // ShadowBias is normalized [0,1] shadow-depth, not a world-space offset.
    float receiver_depth = projected.z - ubo.shadow_parameters.y;
    float visibility = 0.0;
    float texel = max(ubo.shadow_parameters.w, 0.0);
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            vec2 uv = projected.xy + vec2(x, y) * texel;
            // Border samples are explicitly fully lit. This avoids depending
            // on sampler border behavior in either comparison path.
            if (uv.x < 0.0 || uv.x > 1.0 ||
                uv.y < 0.0 || uv.y > 1.0) {
                visibility += 1.0;
            } else if (ubo.shadow_state.z >= 0.5) {
                visibility += texture(directional_shadow_map,
                    vec3(uv, receiver_depth));
            } else {
                float stored_depth = texture(directional_shadow_depth, uv).r;
                visibility += receiver_depth <= stored_depth ? 1.0 : 0.0;
            }
        }
    }
    visibility /= 9.0;
    return mix(1.0, visibility,
        clamp(ubo.shadow_parameters.x, 0.0, 1.0));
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
    // Bit 11 explicitly disables vertex tint for imported materials. Unflagged
    // legacy/procedural draws keep their existing vertex-color behavior.
    bool ignore_vertex_colors = (packed_flags & 2048) != 0;
    vec3 base_color = (ignore_vertex_colors ? vec3(1.0) : v_color) *
        v_base_color.rgb * texture_color.rgb;
    vec3 light_dir = normalize(-ubo.light_direction.xyz);
    float n_dot_l = max(dot(normal, light_dir), 0.0);
    float shadow = directional_shadow(v_world_position, normal, n_dot_l);
    float specular_power = mix(96.0, 2.0, roughness);
    float specular_term = pow(n_dot_l, specular_power);
    vec3 f0 = mix(vec3(0.04), base_color, metallic);
    vec3 diffuse = base_color * (1.0 - metallic) * n_dot_l;
    vec3 specular = f0 * specular_term * (1.0 - roughness * 0.5);
    vec3 ambient = base_color * 0.18 * occlusion;
    vec3 lit_color =
        ambient + shadow * ubo.light_color.rgb * (diffuse + specular) + emissive;
    out_color = vec4(lit_color, alpha_mode == 2 ? alpha : 1.0);
}
