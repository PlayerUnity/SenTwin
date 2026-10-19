#version 450
layout(location=0) in vec2 uv0;
layout(location=1) in vec2 uv1;
layout(location=0) out vec4 mask;
layout(set=1,binding=0) uniform sampler2D base_color_texture;
layout(std140,set=1,binding=6) uniform MaterialUvData {
    mat4 transforms[6]; uvec4 texcoord_sets_0; uvec4 texcoord_sets_1;
} material_uv;
layout(set=2,binding=1) uniform sampler2D scene_depth;
layout(push_constant) uniform Selection { mat4 mvp; vec4 color; vec4 factors; } selected;
void main() {
    // Only visible geometry contributes; no box edges or internal triangle edges.
    float depth = texelFetch(scene_depth, ivec2(gl_FragCoord.xy), 0).r;
    if (gl_FragCoord.z > depth + 0.000002) discard;
    int flags = int(selected.factors.w + 0.5);
    int alpha_mode = flags % 4;
    float alpha = selected.color.a;
    if (alpha_mode != 0 && (flags & 16) != 0) {
        vec2 uv = material_uv.texcoord_sets_0.x == 1u ? uv1 : uv0;
        uv = (mat3(material_uv.transforms[0]) * vec3(uv,1)).xy;
        alpha *= texture(base_color_texture, uv).a;
    }
    if ((alpha_mode == 1 && alpha < selected.factors.z) ||
        (alpha_mode == 2 && alpha <= 0.01)) discard;
    mask = vec4(1);
}
