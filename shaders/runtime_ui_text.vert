#version 450
layout(push_constant) uniform UIConstants {
    vec4 rect;
    vec4 color;
    vec2 viewport;
    vec2 unused;
    vec4 uv_rect;
} ui;
layout(location = 0) out vec2 outUv;
void main() {
    const vec2 corner[6] = vec2[6](
        vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(1.0, 1.0),
        vec2(0.0, 0.0), vec2(1.0, 1.0), vec2(0.0, 1.0));
    vec2 pixel = ui.rect.xy + corner[gl_VertexIndex] * ui.rect.zw;
    gl_Position = vec4(pixel / ui.viewport * 2.0 - 1.0, 0.0, 1.0);
    outUv = ui.uv_rect.xy + corner[gl_VertexIndex] * ui.uv_rect.zw;
}
