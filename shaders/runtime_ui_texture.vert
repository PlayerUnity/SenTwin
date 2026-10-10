#version 450
layout(push_constant) uniform UIConstants {
    vec4 vertices[3];
    vec4 color;
    vec2 viewport;
} ui;
layout(location = 0) out vec2 outUv;
void main() {
    vec4 v = ui.vertices[gl_VertexIndex];
    gl_Position = vec4(v.xy / ui.viewport * 2.0 - 1.0, 0.0, 1.0);
    outUv = v.zw;
}
