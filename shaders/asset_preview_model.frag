#version 450
#extension GL_GOOGLE_include_directive : require
#include "normal_surface.glsl"
layout(location=0) in vec3 worldNormal;
layout(location=1) flat in float transformParity;
layout(location=0) out vec4 color;
layout(set=0,binding=0) uniform PreviewView { mat4 viewProjection; vec4 light; vec4 ambient; } camera;
layout(push_constant) uniform Draw { mat4 model; vec4 baseColor; vec4 material; } draw;
void main() {
    vec3 n=sentwin_safe_normalize(worldNormal,vec3(0,1,0));
    if((gl_FrontFacing?1.0:-1.0)*transformParity<0.0)n=-n;
    float diffuse=max(dot(n,-normalize(camera.light.xyz)),0);
    float metallic=clamp(draw.material.x,0,1),roughness=clamp(draw.material.y,0.04,1);
    vec3 halfVector=normalize(-normalize(camera.light.xyz)+vec3(0,0,1));
    vec3 specular=mix(vec3(0.04),draw.baseColor.rgb,metallic)*
        pow(max(dot(n,halfVector),0),mix(128,2,roughness));
    vec3 c=draw.baseColor.rgb*(camera.ambient.rgb+(1-metallic)*diffuse*camera.light.w)+specular;
    c=c/(c+vec3(1));
    color=vec4(pow(max(c,vec3(0)),vec3(1.0/2.2)),1);
}
