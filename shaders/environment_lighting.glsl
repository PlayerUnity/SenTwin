#ifndef SENTWIN_ENVIRONMENT_LIGHTING
#define SENTWIN_ENVIRONMENT_LIGHTING
layout(std140,set=0,binding=4) uniform EnvironmentData { vec4 state; vec4 rotation; } environment_data;
layout(set=0,binding=5) uniform samplerCube environment_diffuse;
layout(set=0,binding=6) uniform samplerCube environment_specular;
layout(set=0,binding=7) uniform sampler2D environment_brdf;
layout(set=0,binding=8) uniform samplerCube environment_radiance;
bool sentwin_has_environment_map() { return environment_data.state.x > .5 && environment_data.state.x < 1.5; }
bool sentwin_has_daylight_sky() { return environment_data.state.x > 1.5; }
bool sentwin_neutral_scene_preview() { return environment_data.rotation.z > .5; }

const vec3 SENTWIN_DAYLIGHT_GROUND = vec3(.15, .13, .11);
const vec3 SENTWIN_DAYLIGHT_HORIZON = vec3(.48, .51, .55);
const vec3 SENTWIN_DAYLIGHT_ZENITH = vec3(.20, .32, .53);

vec3 sentwin_daylight_sky(float height) {
    if (height >= 0.0)
        return mix(SENTWIN_DAYLIGHT_HORIZON, SENTWIN_DAYLIGHT_ZENITH, smoothstep(0.0, 1.0, height));
    return mix(SENTWIN_DAYLIGHT_HORIZON, SENTWIN_DAYLIGHT_GROUND, smoothstep(0.0, .75, -height));
}

vec3 sentwin_daylight_lighting(vec3 base, float metallic, float roughness, vec3 N, vec3 V, float ao) {
    // The hemisphere averages approximate diffuse irradiance divided by pi.
    vec3 sky_average = mix(SENTWIN_DAYLIGHT_HORIZON, SENTWIN_DAYLIGHT_ZENITH, .55);
    vec3 ground_average = mix(SENTWIN_DAYLIGHT_GROUND, SENTWIN_DAYLIGHT_HORIZON, .2);
    vec3 diffuse_sky = mix(ground_average, sky_average, .5 + .5 * N.y);
    vec3 hemisphere_average = (sky_average + ground_average) * .5;
    vec3 reflection = reflect(-V, N);
    vec3 reflected_sky = mix(sentwin_daylight_sky(reflection.y), hemisphere_average, roughness * roughness);
    vec3 f0 = mix(vec3(.04), base, metallic);
    float grazing = pow(1.0 - clamp(dot(N, V), 0.0, 1.0), 5.0);
    vec3 reflection_weight = mix(f0, max(vec3(1.0 - roughness), f0), grazing);
    vec3 diffuse = (1.0 - reflection_weight) * (1.0 - metallic) * base * diffuse_sky * clamp(ao, 0.0, 1.0);
    return diffuse + reflected_sky * reflection_weight;
}
vec3 sentwin_environment_direction(vec3 d) {
    float c=environment_data.rotation.x,s=environment_data.rotation.y;
    // Inverse of right-handed +Y author rotation; shared by lighting and sky.
    return vec3(c*d.x-s*d.z,d.y,s*d.x+c*d.z);
}
vec3 sentwin_environment(vec3 base,float metallic,float roughness,vec3 N,vec3 V,float ao) {
    if(environment_data.state.x<.5)return sentwin_simple_diffuse_environment(base,metallic,ao)*environment_data.state.y;
    N=sentwin_safe_normalize(N,vec3(0,0,1));V=sentwin_safe_normalize(V,N);
    float nv=clamp(dot(N,V),0.0,1.0);if(nv<=1e-6)return vec3(0);
    float r=clamp(roughness,.04,1.0);
    if (sentwin_has_daylight_sky())
        return sentwin_daylight_lighting(base, metallic, r, N, V, ao) * environment_data.state.y;
    vec3 f0=mix(vec3(.04),base,metallic);
    vec2 ab=texture(environment_brdf,vec2(nv,r)).rg;
    vec3 reflected_energy=f0*ab.x+ab.y;
    // The LUT integrates GGX reflection over the hemisphere. Use its energy
    // remainder for Lambert diffuse instead of a smooth-interface Fresnel
    // evaluated at N·V, which incorrectly removes all diffuse at grazing
    // even when the rough specular lobe reflects only part of the energy.
    vec3 diffuse_weight=clamp(1.0-reflected_energy,0.0,1.0)*(1.0-metallic);
    // Diffuse texture ALREADY stores E/PI. AO is diffuse indirect only.
    vec3 diffuse=diffuse_weight*base*texture(environment_diffuse,sentwin_environment_direction(N)).rgb*clamp(ao,0.0,1.0);
    vec3 R=reflect(-V,N);
    float max_lod=environment_data.state.z;
    float lod=r*max_lod;
    // Mip0 is baked at r=.04, not a delta at r=0. Preserve that endpoint
    // while retaining the offline r=mip/maxLOD mapping for every other mip.
    if(max_lod>0.0 && r<1.0/max_lod)lod=max(0.0,(r-.04)/(1.0/max_lod-.04));
    vec3 specular=textureLod(environment_specular,sentwin_environment_direction(R),lod).rgb*reflected_energy;
    return (diffuse+specular)*environment_data.state.y;
}
#endif
