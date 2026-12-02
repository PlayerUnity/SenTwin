#ifndef SENTWIN_POINT_SHADOW
#define SENTWIN_POINT_SHADOW
layout(std140,set=0,binding=14) uniform PointShadows {
    mat4 world_to_shadow[6];vec4 position_range;vec4 parameters;vec4 state;
} point_shadow;
layout(set=0,binding=15) uniform sampler2D point_depth0;
layout(set=0,binding=16) uniform sampler2D point_depth1;
layout(set=0,binding=17) uniform sampler2D point_depth2;
layout(set=0,binding=18) uniform sampler2D point_depth3;
layout(set=0,binding=19) uniform sampler2D point_depth4;
layout(set=0,binding=20) uniform sampler2D point_depth5;
uint sentwin_point_face(vec3 ray) {
    vec3 a=abs(ray);
    if(a.x>=a.y && a.x>=a.z)return ray.x>=0?0u:1u;
    if(a.y>=a.z)return ray.y>=0?2u:3u;
    return ray.z>=0?4u:5u;
}
float sentwin_point_depth(uint face,ivec2 p) {
    if(face==0u)return texelFetch(point_depth0,p,0).r;
    if(face==1u)return texelFetch(point_depth1,p,0).r;
    if(face==2u)return texelFetch(point_depth2,p,0).r;
    if(face==3u)return texelFetch(point_depth3,p,0).r;
    if(face==4u)return texelFetch(point_depth4,p,0).r;
    return texelFetch(point_depth5,p,0).r;
}
float sentwin_point_tap(vec3 direction,float radius,int size) {
    uint face=sentwin_point_face(direction);
    float axis=radius*max(abs(direction.x),max(abs(direction.y),abs(direction.z)));
    if(axis<point_shadow.state.x)return 1.0;
    vec4 clip=point_shadow.world_to_shadow[face]*vec4(point_shadow.position_range.xyz+direction*radius,1);
    if(any(isnan(clip))||any(isinf(clip))||clip.w<=0.0)return 1.0;
    vec2 uv=clip.xy/clip.w;
    if(any(lessThan(uv,vec2(-1e-4)))||any(greaterThan(uv,vec2(1.0001))))return 1.0;
    // Recompute Z for EACH direction/face. Radial distance/Range is NOT the
    // attachment encoding. Clamp only roundoff after directional face choice.
    float n=point_shadow.state.x,f=point_shadow.state.y;
    float z=f/(f-n)*(1.0-n/axis);
    ivec2 p=clamp(ivec2(floor(uv*float(size))),ivec2(0),ivec2(size-1));
    return z-point_shadow.parameters.y<=sentwin_point_depth(face,p)?1.0:0.0;
}
float sentwin_point_visibility(uint light,vec3 position,vec3 normal,vec4 light_position_range) {
    if(point_shadow.state.z<.5 || uint(point_shadow.state.w)!=light+1u || point_shadow.parameters.x<=0.0)return 1.0;
    if(any(notEqual(light_position_range,point_shadow.position_range)))return 1.0;
    vec3 original=position-point_shadow.position_range.xyz;
    float radius0=length(original);
    if(isnan(radius0)||isinf(radius0)||radius0<=1e-6||radius0>=point_shadow.position_range.w)return 1.0;
    vec3 ray=position+normal*point_shadow.parameters.z-point_shadow.position_range.xyz;
    float radius=length(ray);
    if(isnan(radius)||isinf(radius)||radius<=1e-6||radius>point_shadow.position_range.w)return 1.0;
    vec3 d=ray/radius,t,b;
    // Frisvad ONB in direction space: no cube-face-dependent kernel rotation.
    if(d.z<-.999999){t=vec3(0,-1,0);b=vec3(-1,0,0);}
    else {float a=1.0/(1.0+d.z),k=-d.x*d.y*a;t=vec3(1.0-d.x*d.x*a,k,-d.x);b=vec3(k,1.0-d.y*d.y*a,-d.y);}
    int size=int(round(1.0/point_shadow.parameters.w));if(size<=0)return 1.0;
    float visible=0.0,step_angle=2.0*point_shadow.parameters.w;
    for(int y=-1;y<=1;++y)for(int x=-1;x<=1;++x) {
        vec3 tap=normalize(d+step_angle*(float(x)*t+float(y)*b));
        visible+=sentwin_point_tap(tap,radius,size);
    }
    return mix(1.0,visible/9.0,clamp(point_shadow.parameters.x,0.0,1.0));
}
#endif
