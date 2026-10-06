#version 450

layout(push_constant) uniform UIConstants {
    vec4 rect;      // pixel x, y, width, height
    vec4 color;
    vec2 viewport;  // Game View render target pixel size
} ui;

void main() {
    const vec2 corner[6] = vec2[6](
        vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(1.0, 1.0),
        vec2(0.0, 0.0), vec2(1.0, 1.0), vec2(0.0, 1.0));
    vec2 pixel = ui.rect.xy + corner[gl_VertexIndex] * ui.rect.zw;
    vec2 ndc = pixel / ui.viewport * 2.0 - 1.0;
    gl_Position = vec4(ndc, 0.0, 1.0);
}
