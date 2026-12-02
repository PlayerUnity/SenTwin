#ifndef SENTWIN_DISPLAY_TRANSFORM_GLSL
#define SENTWIN_DISPLAY_TRANSFORM_GLSL
float sentwin_radiance(float x) { return isnan(x) || isinf(x) ? 0.0 : clamp(x, 0.0, 65504.0); }
vec3 sentwin_safe_radiance(vec3 x) { return vec3(sentwin_radiance(x.r),sentwin_radiance(x.g),sentwin_radiance(x.b)); }
float sentwin_filmic_fit(float x) {
    // Narkowicz 2016 ACES approximation; NOT full ACES color management.
    if (x > 1.0) { float y=1.0/x; return clamp((2.51+.03*y)/(2.43+.59*y+.14*y*y),0.0,1.0); }
    return clamp(x*(2.51*x+.03)/(x*(2.43*x+.59)+.14),0.0,1.0);
}
vec3 sentwin_display_transform(vec3 hdr, float ev, uint mode) {
    if (isnan(ev) || isinf(ev)) ev=0.0;
    vec3 x=sentwin_safe_radiance(hdr)*exp2(clamp(ev,-16.0,16.0));
    return mode==1u ? vec3(sentwin_filmic_fit(x.r),sentwin_filmic_fit(x.g),sentwin_filmic_fit(x.b)) : clamp(x,0.0,1.0);
}
#endif
