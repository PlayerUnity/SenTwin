#version 450
layout(location=0) out vec4 color;
layout(set=2,binding=0) uniform sampler2D selection_mask;
layout(push_constant) uniform Selection { mat4 model; vec4 color; vec4 factors; } selected;
void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    ivec2 size = textureSize(selection_mask, 0);
    vec2 center = texelFetch(selection_mask,p,0).rg;
    int diagnostic_view = int(selected.factors.x + 0.5);
    bool visible_only = selected.factors.y > 0.5;
    if (diagnostic_view == 3) { color = texelFetch(selection_mask,p,0); color.a = 1; return; }
    if (diagnostic_view == 1) { color = vec4(vec3(center.r),1); return; }
    // Both sides of the edge use the complete selected silhouette.
    if ((visible_only ? center.r : center.g) > 0.5) {
        if (diagnostic_view == 2) { color = vec4(0,0,0,1); return; }
        discard;
    }
    float edge = 0;
    for (int y=-2;y<=2;++y) for (int x=-2;x<=2;++x) {
        ivec2 q = p+ivec2(x,y);
        if (x*x+y*y <= 4 && all(greaterThanEqual(q,ivec2(0))) && all(lessThan(q,size))) {
            vec2 coverage = texelFetch(selection_mask,q,0).rg;
            edge = max(edge, visible_only ? coverage.r : coverage.g);
        }
    }
    if (edge < 0.5) {
        if (diagnostic_view == 2) { color = vec4(0,0,0,1); return; }
        discard;
    }
    color = selected.color;
}
