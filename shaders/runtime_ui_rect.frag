#version 450
layout(push_constant) uniform UIConstants {
    vec4 vertices[3];
    vec4 color;
    vec2 viewport;
} ui;
layout(location = 0) out vec4 outColor;
void main() { outColor = ui.color; }
