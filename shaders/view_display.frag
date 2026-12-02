#version 450
#extension GL_GOOGLE_include_directive : require
#include "display_transform.glsl"
layout(set=0,binding=0) uniform sampler2D sceneColor;
layout(push_constant) uniform Display { float exposureEV; uint mode; } display;
layout(location=0) in vec2 uv;
layout(location=0) out vec4 color;
// Display-linear output. The SRGB attachment encodes, never this Shader.
void main() { color=vec4(sentwin_display_transform(texture(sceneColor,uv).rgb,display.exposureEV,display.mode),1.0); }
