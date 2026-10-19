#version 450

layout(location = 0) in vec3 v_near_point;
layout(location = 1) in vec3 v_far_point;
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

float compute_depth(vec3 position) {
    vec4 clip = ubo.projection * ubo.view * vec4(position, 1.0);
    return clip.z / clip.w;
}

float ray_plane_intersection(vec3 ray_near, vec3 ray_far) {
    vec3 ray_direction = ray_far - ray_near;
    if (abs(ray_direction.y) < 0.0001) return -1.0;
    return -ray_near.y / ray_direction.y;
}

float pristine_grid_line(vec2 uv) {
    vec2 dudv = max(fwidth(uv), vec2(1e-6));
    vec2 uv_mod = fract(uv);
    vec2 uv_distance = min(uv_mod, 1.0 - uv_mod);
    vec2 distance_in_pixels = uv_distance / dudv;
    vec2 line_alpha = 1.0 - smoothstep(
        vec2(0.0), vec2(1.0), distance_in_pixels);
    float alpha = max(line_alpha.x, line_alpha.y);
    float density = max(dudv.x, dudv.y);
    float density_fade = 1.0 - smoothstep(0.5, 1.0, density);
    return alpha * density_fade;
}

float view_angle_fade(vec3 world_position, vec3 camera_position) {
    vec3 view_direction = normalize(world_position - camera_position);
    return smoothstep(0.0, 0.15, abs(view_direction.y));
}

void main() {
    float t = ray_plane_intersection(v_near_point, v_far_point);
    if (t < 0.0) discard;

    vec3 world_position =
        v_near_point + t * (v_far_point - v_near_point);
    float depth = compute_depth(world_position);
    if (depth < 0.0 || depth > 1.0) discard;

    // Infernux derives the camera position from the rigid view matrix instead
    // of using the interpolated near point. This removes camera-motion shimmer
    // from distance-based fading.
    vec3 camera_position =
        -(transpose(mat3(ubo.view)) * ubo.view[3].xyz);
    float spacing = max(object.material_factors.x, 0.1);
    vec2 coordinate = world_position.xz / spacing;

    float minor = pristine_grid_line(coordinate);
    float major = pristine_grid_line(coordinate / 10.0);
    vec2 minor_derivative = fwidth(coordinate);
    float lod_factor = smoothstep(
        0.3, 0.6, max(minor_derivative.x, minor_derivative.y));
    float near_grid_alpha = minor * 0.18 + major * 0.30;
    float far_grid_alpha = major * 0.30;
    float line_alpha = mix(
        near_grid_alpha, far_grid_alpha, lod_factor);

    float distance_to_camera =
        length(world_position.xz - camera_position.xz);
    float distance_fade = 1.0 - smoothstep(
        15.0 * spacing, 80.0 * spacing, distance_to_camera);
    float angle_fade = view_angle_fade(
        world_position, camera_position);
    float alpha = line_alpha * distance_fade * angle_fade;
    if (alpha < 0.005) discard;

    gl_FragDepth = depth;
    out_color = vec4(vec3(0.32), alpha);
}
