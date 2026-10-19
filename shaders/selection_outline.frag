#version 450
layout(location=0) out vec4 color;
layout(set=2,binding=0) uniform sampler2D selection_mask;
void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    ivec2 size = textureSize(selection_mask, 0);
    if (texelFetch(selection_mask,p,0).r > 0.5) discard;
    float edge = 0;
    for (int y=-2;y<=2;++y) for (int x=-2;x<=2;++x) {
        ivec2 q = p+ivec2(x,y);
        if (x*x+y*y <= 4 && all(greaterThanEqual(q,ivec2(0))) && all(lessThan(q,size)))
            edge = max(edge,texelFetch(selection_mask,q,0).r);
    }
    if (edge < 0.5) discard;
    color = vec4(1.0,0.38,0.04,1.0);
}
