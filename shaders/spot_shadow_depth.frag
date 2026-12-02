#version 450
#extension GL_GOOGLE_include_directive : require
#include "material_alpha.glsl"
layout(set=0,binding=0) uniform sampler2D base_color_texture;
layout(std140,set=0,binding=6) uniform MaterialUvData {mat4 transforms[6];uvec4 sets0;uvec4 sets1;vec4 emissive;} material_uv;
layout(location=0) in vec2 v_uv0;
layout(location=1) in vec2 v_uv1;
layout(location=2) flat in vec4 v_alpha; // opacity, cutoff, alpha mode, has BaseColor map
void main(){
    float sampled=v_alpha.w>.5?texture(base_color_texture,sentwin_material_uv(material_uv.transforms[0],material_uv.sets0.x,v_uv0,v_uv1)).a:1.0;
    if(sentwin_alpha_discard(int(v_alpha.z+.5),sentwin_material_alpha(v_alpha.x,sampled),v_alpha.y))discard;
}
