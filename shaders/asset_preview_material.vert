#version 450
#extension GL_GOOGLE_include_directive : require
#include "normal_surface.glsl"
layout(location=0) in vec3 position;
layout(location=1) in vec3 normal;
layout(location=2) in vec2 uv;
layout(location=0) out vec3 v_color;
layout(location=1) out vec3 v_normal;
layout(location=2) out vec4 v_base_color;
layout(location=3) out vec4 v_material_factors;
layout(location=4) out vec2 v_texcoord0;
layout(location=5) out vec2 v_texcoord1;
layout(location=6) out vec3 v_world_position;
layout(location=7) flat out float v_transform_parity;
layout(set=0,binding=0) uniform PreviewView { mat4 viewProjection; vec4 light; vec4 ambient; vec4 position; } camera;
layout(push_constant) uniform Draw { mat4 model; vec4 baseColor; vec4 material; } draw;
void main(){
    vec4 world=draw.model*vec4(position,1);
    gl_Position=camera.viewProjection*world;
    v_color=vec3(1);v_normal=sentwin_preview_normal(mat3(draw.model),normal);
    v_transform_parity=sentwin_transform_parity(mat3(draw.model));
    v_base_color=draw.baseColor;v_material_factors=draw.material;
    v_texcoord0=uv;v_texcoord1=uv;v_world_position=world.xyz;
}
