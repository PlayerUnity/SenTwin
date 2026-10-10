#version 450
layout(set = 0, binding = 0) uniform sampler2D glyphAtlas;
layout(push_constant) uniform UIConstants {
    vec4 vertices[3];
    vec4 color;
    vec2 viewport;
} ui;
layout(location = 0) in vec2 inUv;
layout(location = 0) out vec4 outColor;
void main() { outColor = vec4(ui.color.rgb, ui.color.a * texture(glyphAtlas, inUv).r); }
