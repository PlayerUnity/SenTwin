#version 450
layout(location=0) in vec3 position;
layout(location=1) in vec3 normal;
layout(location=0) out vec3 worldNormal;
layout(set=0,binding=0) uniform PreviewView { mat4 viewProjection; vec4 light; vec4 ambient; } camera;
layout(push_constant) uniform Draw { mat4 model; vec4 baseColor; vec4 material; } draw;
void main() {
    gl_Position=camera.viewProjection*draw.model*vec4(position,1);
    worldNormal=transpose(inverse(mat3(draw.model)))*normal;
}
