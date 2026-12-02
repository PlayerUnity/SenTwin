#version 450
// Test-only raw depth sampling into the existing RGBA32F readback fixture.
// NOT the formal Point lighting/PCF implementation; never packaged in Player.
layout(set=0,binding=10) uniform sampler2D depth_image;
layout(push_constant) uniform Object {mat4 model;mat4 normal_matrix;vec4 base_color;vec4 material;} object;
layout(location=0) out vec4 color;
void main(){
    ivec2 size=textureSize(depth_image,0);
    ivec2 p=clamp(ivec2(floor(object.base_color.xy*vec2(size))),ivec2(0),size-1);
    float d=texelFetch(depth_image,p,0).r;color=vec4(d,d,d,1);
}
