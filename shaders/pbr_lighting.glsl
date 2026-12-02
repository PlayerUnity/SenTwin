#ifndef SENTWIN_PBR_LIGHTING_GLSL
#define SENTWIN_PBR_LIGHTING_GLSL
#include "normal_surface.glsl"
const float SENTWIN_PI = 3.14159265358979323846;
// Perceptual roughness r -> GGX slope alpha=r^2; alpha^2=r^4.
// Return BRDF * NoL (radiance and visibility applied by the caller).
vec3 sentwin_pbr_direct(vec3 B, float metallic, float roughness, vec3 N, vec3 V, vec3 L) {
    N=sentwin_safe_normalize(N,vec3(0));
    V=sentwin_safe_normalize(V,vec3(0));
    L=sentwin_safe_normalize(L,vec3(0));
    float nv=clamp(dot(N,V),0.0,1.0), nl=clamp(dot(N,L),0.0,1.0);
    if (nv<=1e-6 || nl<=1e-6) return vec3(0);
    vec3 H=sentwin_safe_normalize(V+L,vec3(0));
    if (dot(H,H)<.5) return vec3(0);
    float nh=clamp(dot(N,H),0.0,1.0), vh=clamp(dot(V,H),0.0,1.0);
    float r=clamp(roughness,.04,1.0), a=r*r, a2=a*a;
    float q=(1.0-nh*nh)+nh*nh*a2;
    float D=a2/(SENTWIN_PI*q*q); // Trowbridge-Reitz/GGX
    // Exact separable Smith G1(nv)*G1(nl)/(4*nv*nl), factored to
    // cancel nv/nl analytically; no coarse epsilon flattening the GGX peak.
    float vis=1.0/((nv+sqrt(a2+(1.0-a2)*nv*nv))*(nl+sqrt(a2+(1.0-a2)*nl*nl)));
    vec3 f0=mix(vec3(.04),B,metallic);
    float t=1.0-vh, t2=t*t;
    vec3 F=f0+(vec3(1)-f0)*(t2*t2*t);
    vec3 diffuse=(vec3(1)-F)*(1.0-metallic)*B/SENTWIN_PI;
    return (diffuse+D*vis*F)*nl;
}
vec3 sentwin_simple_diffuse_environment(vec3 B,float metallic,float ao) {
    // Transitional diffuse-only constant irradiance approximation, NOT IBL.
    // No indirect specular; metals intentionally have no diffuse fallback.
    vec3 f0=mix(vec3(.04),B,metallic);
    return B*(vec3(1)-f0)*(1.0-metallic)*.18*clamp(ao,0.0,1.0);
}
#endif
