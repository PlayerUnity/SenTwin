#ifndef SENTWIN_NORMAL_SURFACE_GLSL
#define SENTWIN_NORMAL_SURFACE_GLSL

bool sentwin_finite(float value) { return !isnan(value) && !isinf(value); }
float sentwin_max_abs(vec3 value) { return max(max(abs(value.x), abs(value.y)), abs(value.z)); }

vec3 sentwin_safe_normalize(vec3 value, vec3 fallback) {
    float scale = sentwin_max_abs(value);
    if (!sentwin_finite(scale) || scale <= 1e-20) return fallback;
    vec3 scaled = value / scale;
    float length_squared = dot(scaled, scaled);
    return sentwin_finite(length_squared) && length_squared > 1e-12
        ? scaled * inversesqrt(length_squared) : fallback;
}

// Keep a raster-visible shading normal just inside the view hemisphere at
// silhouettes. Do not flip it: keep its tangent-plane direction for the
// reflection and leave valid normals and real single-sided back faces alone.
// Both arguments are unit vectors (or zero for an unavailable view).
vec3 sentwin_view_hemisphere_normal(vec3 normal, vec3 view_dir) {
    const float min_view_cosine = 2e-6; // above the direct/IBL rejection epsilon
    float nv = dot(normal, view_dir);
    if (nv >= min_view_cosine || dot(view_dir, view_dir) < 0.5) return normal;
    vec3 tangent = normal - nv * view_dir;
    vec3 tangent_dir = sentwin_safe_normalize(tangent, vec3(0.0));
    return sentwin_safe_normalize(tangent_dir + min_view_cosine * view_dir, view_dir);
}

float sentwin_transform_parity(mat3 model) {
    float scale = max(max(sentwin_max_abs(model[0]), sentwin_max_abs(model[1])), sentwin_max_abs(model[2]));
    if (!sentwin_finite(scale) || scale <= 1e-20) return 1.0;
    return determinant(model / scale) < 0.0 ? -1.0 : 1.0;
}

// Preview-only inverse; production vertices consume the existing CPU normal
// matrix. Returning zero lets the fragment use a geometric fallback.
vec3 sentwin_preview_normal(mat3 model, vec3 normal) {
    float scale = max(max(sentwin_max_abs(model[0]), sentwin_max_abs(model[1])), sentwin_max_abs(model[2]));
    if (!sentwin_finite(scale) || scale <= 1e-20) return vec3(0.0);
    mat3 scaled = model / scale;
    float d = determinant(scaled);
    if (!sentwin_finite(d) || abs(d) <= 1e-12) return vec3(0.0);
    return sentwin_safe_normalize(transpose(inverse(scaled)) * normal, vec3(0.0));
}

// Inputs use the Normal slot's transformed UV, never the BaseColor slot.
// Divide by det up to a positive scale: only its sign is needed to retain
// mirrored-UV handedness after normalization. No huge reciprocal is formed.
vec3 sentwin_normal_from_derivatives(vec3 normal, vec3 position_dx, vec3 position_dy,
    vec2 uv_dx, vec2 uv_dy, vec3 tangent_normal) {
    float uv_scale = max(max(abs(uv_dx.x), abs(uv_dx.y)), max(abs(uv_dy.x), abs(uv_dy.y)));
    float position_scale = max(sentwin_max_abs(position_dx), sentwin_max_abs(position_dy));
    if (!sentwin_finite(uv_scale) || uv_scale <= 1e-20 ||
        !sentwin_finite(position_scale) || position_scale <= 1e-20) return normal;
    vec2 dx = uv_dx / uv_scale, dy = uv_dy / uv_scale;
    float d = dx.x * dy.y - dx.y * dy.x;
    float uv_product = length(dx) * length(dy);
    if (!sentwin_finite(d) || uv_product <= 1e-30 || abs(d) <= 1e-6 * uv_product) return normal;
    vec3 px = position_dx / position_scale, py = position_dy / position_scale;
    float orientation = d < 0.0 ? -1.0 : 1.0;
    vec3 tangent_raw = (px * dy.y - py * dx.y) * orientation;
    vec3 bitangent_raw = (py * dx.x - px * dy.x) * orientation;
    vec3 tangent_projected = tangent_raw - normal * dot(normal, tangent_raw);
    if (dot(tangent_projected, tangent_projected) <= 1e-12 * dot(tangent_raw, tangent_raw)) return normal;
    vec3 tangent = sentwin_safe_normalize(tangent_projected, vec3(0.0));
    vec3 bitangent_axis = cross(normal, tangent);
    float handedness = dot(bitangent_axis, bitangent_raw);
    if (!sentwin_finite(handedness) || abs(handedness) <= 1e-6 * length(bitangent_raw)) return normal;
    vec3 bitangent = bitangent_axis * (handedness < 0.0 ? -1.0 : 1.0);
    // A zero (or filtering-roundoff-sized) decoded texel is not a direction.
    if (dot(tangent_normal, tangent_normal) <= 1e-8) return normal;
    vec3 mapped = sentwin_safe_normalize(tangent_normal, vec3(0.0, 0.0, 1.0));
    return sentwin_safe_normalize(mat3(tangent, bitangent, normal) * mapped, normal);
}

#endif
