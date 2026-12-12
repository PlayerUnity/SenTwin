#version 450
#extension GL_GOOGLE_include_directive : require
#include "display_transform.glsl"
#include "pbr_lighting.glsl"
#include "environment_lighting.glsl"

layout(location = 0) in vec2 v_ndc;
layout(location = 0) out vec4 out_color;

layout(set = 0, binding = 0) uniform UniformBufferObject {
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

vec3 procedural_background(float height) {
    // Linear radiance for the HDR display pass. A narrow horizon transition
    // keeps exposure from turning the lower half of the sky into white haze.
    vec3 horizon = vec3(0.14, 0.25, 0.40);
    vec3 zenith = vec3(0.025, 0.10, 0.30);
    vec3 sky = mix(horizon, zenith, pow(smoothstep(0.0, 0.75, max(height, 0.0)), 0.65));
    return mix(vec3(0.10, 0.11, 0.12), sky, smoothstep(-0.022, 0.014, height));
}

vec3 world_view_direction(vec2 ndc) {
    vec4 view_position = inverse(ubo.projection) * vec4(ndc, 1.0, 1.0);
    vec3 view_direction = normalize(view_position.xyz / view_position.w);
    return normalize((inverse(ubo.view) * vec4(view_direction, 0.0)).xyz);
}

vec3 procedural_sun(vec3 direction) {
    vec3 sun_direction = sentwin_safe_normalize(-ubo.light_direction.xyz, vec3(0.0, -1.0, 0.0));
    float above_horizon = smoothstep(0.0, 0.025, sun_direction.y) *
        smoothstep(0.0, 0.025, direction.y);
    float alignment = clamp(dot(direction, sun_direction), 0.0, 1.0);
    // A readable disk in a viewport, with a soft outer edge and a fainter halo.
    float disk = smoothstep(cos(radians(1.25)), cos(radians(0.9)), alignment);
    float halo = 0.12 * pow(alignment, 24.0);
    return ubo.light_color.rgb * ((4.0 * disk + halo) * above_horizon);
}

void main() {
    vec3 direction = world_view_direction(v_ndc);
    if(environment_data.state.w>1.5){out_color=vec4(0,0,0,1);return;}
    if(environment_data.state.w>.5 && sentwin_has_environment_map()) {
        out_color=vec4(sentwin_safe_radiance(texture(environment_radiance,sentwin_environment_direction(direction)).rgb*environment_data.state.y),1);return;
    }
    vec3 sun = sentwin_neutral_scene_preview() ? vec3(0.0) : procedural_sun(direction);
    float gain = sentwin_has_daylight_sky() ? environment_data.state.y : 1.0;
    vec3 sky = procedural_background(direction.y) * gain;
    out_color = vec4(sentwin_safe_radiance(sky + sun), 1.0);
}
