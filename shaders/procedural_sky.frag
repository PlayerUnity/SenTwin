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

vec3 linear_color(vec3 srgb) {
    return mix(srgb / 12.92, pow((srgb + 0.055) / 1.055, vec3(2.4)),
        step(vec3(0.04045), srgb));
}

vec3 world_view_direction(vec2 ndc) {
    vec4 view_position = inverse(ubo.projection) * vec4(ndc, 1.0, 1.0);
    vec3 view_direction = normalize(view_position.xyz / view_position.w);
    return normalize((inverse(ubo.view) * vec4(view_direction, 0.0)).xyz);
}

void main() {
    vec3 direction = world_view_direction(v_ndc);
    if(environment_data.state.w>1.5){out_color=vec4(0,0,0,1);return;}
    if(environment_data.state.w>.5 && environment_data.state.x>.5) {
        out_color=vec4(sentwin_safe_radiance(texture(environment_radiance,sentwin_environment_direction(direction)).rgb*environment_data.state.y),1);return;
    }
    if (object.base_color.x > 0.5) {
        // Neutral editor environment, independent of scene lights. Narrow
        // horizon haze, not a blurred full-height gray atmospheric veil.
        vec3 horizon = linear_color(vec3(0.80, 0.94, 0.95));
        vec3 upper = linear_color(vec3(0.43, 0.56, 0.74));
        vec3 ground = linear_color(vec3(0.39, 0.37, 0.35));
        vec3 sky = mix(horizon, upper, pow(smoothstep(0.0, 0.55, max(direction.y, 0.0)), 0.65));
        out_color = vec4(sentwin_safe_radiance(mix(ground, sky, smoothstep(-0.022, 0.014, direction.y))), 1.0);
        return;
    }
    float altitude = clamp(direction.y, 0.0, 1.0);

    // A compact atmospheric-scattering approximation: broad Mie haze near
    // the horizon and increasingly saturated Rayleigh blue toward zenith.
    vec3 horizon = vec3(0.56, 0.60, 0.64);
    vec3 low_sky = vec3(0.30, 0.50, 0.72);
    vec3 zenith = vec3(0.075, 0.24, 0.52);
    float horizon_fade = smoothstep(0.0, 0.18, altitude);
    float zenith_fade = pow(smoothstep(0.08, 1.0, altitude), 0.72);
    vec3 sky = mix(horizon, low_sky, horizon_fade);
    sky = mix(sky, zenith, zenith_fade);

    vec3 sun_direction = normalize(-ubo.light_direction.xyz);
    float sun_alignment = max(dot(direction, sun_direction), 0.0);
    float sun_disk = pow(sun_alignment, 900.0);
    float sun_glow = pow(sun_alignment, 18.0) * 0.12;
    vec3 sun_color = max(ubo.light_color.rgb, vec3(0.85, 0.78, 0.65));
    sky += sun_color * (sun_disk * 0.75 + sun_glow);

    // Gentle below-horizon continuation avoids a hard seam when the camera
    // looks slightly downward; scene geometry and grid still render on top.
    float below_horizon = smoothstep(-0.35, 0.0, direction.y);
    sky = mix(vec3(0.34, 0.36, 0.38), sky, below_horizon);
    out_color = vec4(sentwin_safe_radiance(sky), 1.0);
}
