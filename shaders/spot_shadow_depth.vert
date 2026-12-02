#version 450
layout(location=0) in vec3 position;
layout(location=3) in vec2 uv0;
layout(location=4) in vec2 uv1;
layout(location=5) in vec4 m0;
layout(location=6) in vec4 m1;
layout(location=7) in vec4 m2;
layout(location=8) in vec4 m3;
layout(location=9) in vec4 alpha_params;
layout(push_constant) uniform ShadowView {mat4 light_vp;} shadow;
layout(location=0) out vec2 v_uv0;
layout(location=1) out vec2 v_uv1;
layout(location=2) flat out vec4 v_alpha;
void main(){gl_Position=shadow.light_vp*mat4(m0,m1,m2,m3)*vec4(position,1);v_uv0=uv0;v_uv1=uv1;v_alpha=alpha_params;}
