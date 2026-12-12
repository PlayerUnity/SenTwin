
#include "normal_surface.glsl"
#include "pbr_lighting.glsl"
#include "environment_lighting.glsl"
#include "material_alpha.glsl"
#ifndef SENTWIN_MATERIAL_PREVIEW
#include "spot_shadow.glsl"
#ifdef SENTWIN_POINT_SHADOWS
#include "point_shadow.glsl"
#endif
#endif
layout(location = 0) in vec3 v_color;
layout(location = 1) in vec3 v_normal;
layout(location = 2) in vec4 v_base_color;
layout(location = 3) in vec4 v_material_factors;
layout(location = 4) in vec2 v_texcoord0;
layout(location = 5) in vec2 v_texcoord1;
layout(location = 6) in vec3 v_world_position;
layout(location = 7) flat in float v_transform_parity;
layout(location = 0) out vec4 out_color;
layout(set = 1, binding = 0) uniform sampler2D base_color_texture;
#ifndef SENTWIN_MATERIAL_PREVIEW
layout(set = 0, binding = 1) uniform sampler2DShadow directional_shadow_map;
layout(set = 0, binding = 2) uniform sampler2D directional_shadow_depth;
#endif
layout(set = 1, binding = 1) uniform sampler2D normal_texture;
layout(set = 1, binding = 2) uniform sampler2D metallic_texture;
layout(set = 1, binding = 3) uniform sampler2D roughness_texture;
layout(set = 1, binding = 4) uniform sampler2D occlusion_texture;
layout(set = 1, binding = 5) uniform sampler2D emissive_texture;
layout(std140, set = 1, binding = 6) uniform MaterialUvData {
    mat4 transforms[6];
    uvec4 texcoord_sets_0;
    uvec4 texcoord_sets_1;
    vec4 emissive_factor;
    vec4 surface_strengths;
} material_uv;

#ifdef SENTWIN_MATERIAL_PREVIEW
layout(set=0,binding=0) uniform PreviewView { mat4 viewProjection; vec4 light; vec4 ambient; vec4 position; } camera;
#define SENTWIN_LIGHT_DIRECTION camera.light.xyz
#define SENTWIN_LIGHT_COLOR vec3(camera.light.w)
#define SENTWIN_VIEW_VECTOR (camera.position.xyz-v_world_position)
#else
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
#define SENTWIN_LIGHT_DIRECTION ubo.light_direction.xyz
#define SENTWIN_LIGHT_COLOR ubo.light_color.rgb
#define SENTWIN_VIEW_VECTOR (ubo.camera_position.w>.5 ? ubo.camera_position.xyz : ubo.camera_position.xyz-v_world_position)
#endif

#ifndef SENTWIN_MATERIAL_PREVIEW
struct LocalLightRecord {
    vec4 position_range;
    vec4 color_intensity;
    vec4 direction_cos_outer;
    vec4 cone_type;
};
layout(std140, set = 0, binding = 3) uniform LocalLightData {
    uvec4 header;
    LocalLightRecord lights[32];
} local_lights;

#endif

#ifndef SENTWIN_MATERIAL_PREVIEW
layout(push_constant) uniform PushConstantObject {
    mat4 model;
    mat4 normal_matrix;
    vec4 base_color;
    vec4 material_factors;
} object;
#endif

vec2 texture_uv(int semantic) {
    uint texcoord_set = semantic < 4
        ? material_uv.texcoord_sets_0[semantic]
        : material_uv.texcoord_sets_1[semantic - 4];
    return sentwin_material_uv(material_uv.transforms[semantic],texcoord_set,v_texcoord0,v_texcoord1);
}

float directional_shadow(vec3 world_position, vec3 world_normal,
                         float n_dot_l) {
#ifdef SENTWIN_MATERIAL_PREVIEW
    return 1.0;
#else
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
#endif
}

#include "display_transform.glsl"
void main() {
    vec3 position_dx = dFdx(v_world_position);
    vec3 position_dy = dFdy(v_world_position);
    float canonical_face = (gl_FrontFacing ? 1.0 : -1.0) * v_transform_parity;
    // Existing views use a positive viewport and the Vulkan projection Y flip.
    // The derivative normal describes the face as seen by this view; restore
    // authored orientation when using it as a fallback for a bad vertex normal.
    vec3 triangle_normal = sentwin_safe_normalize(cross(position_dy, position_dx), vec3(0.0));
    vec3 geometric_fallback = dot(triangle_normal, triangle_normal) > 0.5
        ? triangle_normal * canonical_face : vec3(0.0, 0.0, 1.0);
    vec3 normal = sentwin_safe_normalize(v_normal, geometric_fallback);
    vec3 geometric_normal = normal; // unperturbed receiver normal for shadow bias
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
    if (has_normal_texture && material_uv.surface_strengths.x > 0.0) {
        vec2 uv_dx = dFdx(normal_uv);
        vec2 uv_dy = dFdy(normal_uv);
        // Linear +Y (green-up) tangent normal. No implicit image/green flip.
        vec3 tangent_normal = texture(normal_texture, normal_uv).xyz * 2.0 - 1.0;
        float strength = material_uv.surface_strengths.x;
        // Homogeneous scaling keeps even large finite gains safe before TBN.
        if (strength > 1.0) tangent_normal.z /= strength;
        else tangent_normal.xy *= strength;
        normal = sentwin_normal_from_derivatives(normal, position_dx, position_dy,
            uv_dx, uv_dy, tangent_normal);
    }
    // Restore authored face orientation after a mirrored world transform.
    // Only explicitly double-sided materials flip their back-face normal.
    if (double_sided && canonical_face < 0.0) {
        normal = -normal;
        geometric_normal = -geometric_normal;
    }

    vec4 texture_color = has_base_color_texture
        ? texture(base_color_texture, base_color_uv)
        : vec4(1.0);
    float alpha = sentwin_material_alpha(v_base_color.a,texture_color.a);
    if (sentwin_alpha_discard(alpha_mode,alpha,v_material_factors.z)) {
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
        ? mix(1.0, texture(occlusion_texture, occlusion_uv).r, material_uv.surface_strengths.y) : 1.0;
    vec3 emissive = material_uv.emissive_factor.rgb * (has_emissive_texture
        ? texture(emissive_texture, emissive_uv).rgb : vec3(material_uv.emissive_factor.w));
    // Bit 11 explicitly disables vertex tint for imported materials. Unflagged
    // legacy/procedural draws keep their existing vertex-color behavior.
    bool ignore_vertex_colors = (packed_flags & 2048) != 0;
    vec3 base_color = (ignore_vertex_colors ? vec3(1.0) : v_color) *
        v_base_color.rgb * texture_color.rgb;
    base_color=clamp(sentwin_safe_radiance(base_color),0.0,1.0);
    vec3 view_dir=sentwin_safe_normalize(SENTWIN_VIEW_VECTOR,vec3(0));
    // A visible triangle can interpolate a normal that faces just past the
    // viewer. Repair only the lighting normal, after authored face handling;
    // shadow receiver bias still uses the unperturbed normal.
    // Require agreement with the visible geometric hemisphere: a degenerate
    // triangle or a view in its own plane does not define a front hemisphere.
    if ((canonical_face > 0.0 || double_sided) &&
        dot(triangle_normal, view_dir) > 0.0 && dot(geometric_normal, triangle_normal) > 0.0)
        normal = sentwin_view_hemisphere_normal(normal, view_dir);
#ifndef SENTWIN_MATERIAL_PREVIEW
    if (sentwin_neutral_scene_preview()) {
        float fill = 0.4 + 0.45 * max(dot(normal, view_dir), 0.0);
        out_color = vec4(sentwin_safe_radiance(base_color * fill + emissive), alpha_mode == 2 ? alpha : 1.0);
        return;
    }
#endif
    vec3 light_dir = sentwin_safe_normalize(-SENTWIN_LIGHT_DIRECTION,vec3(0));
    float shadow = directional_shadow(v_world_position, geometric_normal,
        max(dot(geometric_normal,light_dir),0.0));
    vec3 ambient = sentwin_environment(base_color,metallic,roughness,normal,view_dir,occlusion);
    vec3 lit_color =
        ambient + shadow * SENTWIN_LIGHT_COLOR * sentwin_pbr_direct(base_color,metallic,roughness,normal,view_dir,light_dir) + emissive;
    // One shared BRDF for every direct light. Ambient/AO/emission occur once;
    // directional visibility never attenuates local lights or emission.
#ifndef SENTWIN_MATERIAL_PREVIEW
    for (uint i = 0u; i < min(local_lights.header.x, 32u); ++i) {
        LocalLightRecord light = local_lights.lights[i];
        vec3 to_light = light.position_range.xyz - v_world_position;
        float distance_squared = dot(to_light, to_light);
        float range = light.position_range.w;
        if (distance_squared <= 1e-12 || distance_squared >= range * range)
            continue;
        vec3 local_dir = to_light * inversesqrt(distance_squared);
        float local_n_dot_l = max(dot(normal, local_dir), 0.0);
        if (local_n_dot_l <= 0.0) continue;
        float x_squared = distance_squared / (range * range);
        float window = max(1.0 - x_squared * x_squared, 0.0);
        float attenuation = window * window / (1.0 + distance_squared);
        if (light.cone_type.y > 0.5) {
            float cosine = dot(light.direction_cos_outer.xyz, -local_dir);
            float outer_cosine = light.direction_cos_outer.w;
            float inner_cosine = light.cone_type.x;
            float angular;
            if (light.cone_type.z > 0.5 || inner_cosine <= outer_cosine) {
                angular = cosine >= outer_cosine ? 1.0 : 0.0;
            } else {
                float t = clamp((cosine - outer_cosine) / (inner_cosine - outer_cosine), 0.0, 1.0);
                angular = t * t * (3.0 - 2.0 * t);
            }
            if (angular <= 0.0) continue;
            attenuation *= angular;
            attenuation *= sentwin_spot_visibility(i,v_world_position,geometric_normal);
        }
#ifdef SENTWIN_POINT_SHADOWS
        else attenuation *= sentwin_point_visibility(i,v_world_position,geometric_normal,light.position_range);
#endif
        lit_color += light.color_intensity.rgb * light.color_intensity.w *
            attenuation * sentwin_pbr_direct(base_color,metallic,roughness,normal,view_dir,local_dir);
    }
#endif
    out_color = vec4(sentwin_safe_radiance(lit_color), alpha_mode == 2 ? alpha : 1.0);
}
