#version 450
layout(location=0) in vec3 position;
layout(location=3) in vec2 texcoord0;
layout(location=4) in vec2 texcoord1;
layout(location=0) out vec2 uv0;
layout(location=1) out vec2 uv1;
layout(push_constant) uniform Selection { mat4 mvp; vec4 color; vec4 factors; } selected;
void main() {
    gl_Position = selected.mvp * vec4(position, 1);
    uv0 = texcoord0;
    uv1 = texcoord1;
}
