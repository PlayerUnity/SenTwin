#ifndef SENTWIN_MATERIAL_ALPHA
#define SENTWIN_MATERIAL_ALPHA
vec2 sentwin_material_uv(mat4 transform,uint set,vec2 uv0,vec2 uv1) {
    return (mat3(transform)*vec3(set==1u?uv1:uv0,1)).xy;
}
float sentwin_material_alpha(float opacity,float sampled_alpha) {return clamp(opacity*sampled_alpha,0.0,1.0);}
bool sentwin_alpha_discard(int mode,float alpha,float cutoff) {return mode==1 && alpha<cutoff;}
#endif
