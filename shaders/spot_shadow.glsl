#ifndef SENTWIN_SPOT_SHADOW
#define SENTWIN_SPOT_SHADOW
struct SpotShadowRecord {mat4 world_to_shadow;vec4 parameters;vec4 state;};
layout(std140,set=0,binding=9) uniform SpotShadows {SpotShadowRecord records[4];uvec4 light_slots[8];} spot_shadows;
layout(set=0,binding=10) uniform sampler2D spot_depth0;
layout(set=0,binding=11) uniform sampler2D spot_depth1;
layout(set=0,binding=12) uniform sampler2D spot_depth2;
layout(set=0,binding=13) uniform sampler2D spot_depth3;
float sentwin_spot_depth(uint slot,ivec2 p) {
    // Statically indexed descriptors: no descriptor-indexing feature required.
    if(slot==0u)return texelFetch(spot_depth0,p,0).r;
    if(slot==1u)return texelFetch(spot_depth1,p,0).r;
    if(slot==2u)return texelFetch(spot_depth2,p,0).r;
    return texelFetch(spot_depth3,p,0).r;
}
float sentwin_spot_visibility(uint light,vec3 position,vec3 normal) {
    uint encoded=spot_shadows.light_slots[light/4u][light%4u];if(encoded==0u||encoded>4u)return 1.0;
    uint slot=encoded-1u;SpotShadowRecord shadow=spot_shadows.records[slot];
    if(shadow.state.x<.5||shadow.parameters.x<=0.0)return 1.0;
    vec4 projected=shadow.world_to_shadow*vec4(position+normal*shadow.parameters.z,1);
    if(any(isnan(projected))||any(isinf(projected))||projected.w<=1e-8)return 1.0;
    vec3 p=projected.xyz/projected.w;
    if(any(lessThan(p,vec3(0)))||any(greaterThan(p,vec3(1))))return 1.0;
    int size=int(round(1.0/shadow.parameters.w));if(size<=0)return 1.0;
    ivec2 center=ivec2(floor(p.xy*float(size)));float visible=0.0;
    for(int y=-1;y<=1;++y)for(int x=-1;x<=1;++x) {
        ivec2 tap=center+ivec2(x,y);
        // Out-of-map taps are lit, not clamped to a dark edge texel.
        visible+=any(lessThan(tap,ivec2(0)))||any(greaterThanEqual(tap,ivec2(size)))?1.0:
            (p.z-shadow.parameters.y<=sentwin_spot_depth(slot,tap)?1.0:0.0);
    }
    return mix(1.0,visible/9.0,clamp(shadow.parameters.x,0.0,1.0));
}
#endif
