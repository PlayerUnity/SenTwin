#version 450
// CPU supplies homogeneous clip positions, NOT perspective-divided screen XY.
// Shared local polygon clipping/UVs remain perspective-correct through rasterization.
layout(push_constant) uniform WorldUIConstants {
    vec4 vertices[3];
    vec4 color;
    vec4 uv01;
    vec2 uv2;
} ui;
layout(location = 0) out vec2 outUv;
void main() {
    gl_Position = ui.vertices[gl_VertexIndex];
    outUv = gl_VertexIndex == 0 ? ui.uv01.xy :
        (gl_VertexIndex == 1 ? ui.uv01.zw : ui.uv2);
}
