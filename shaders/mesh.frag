#version 450

layout(location = 0) in vec3 v_color;
layout(location = 1) in vec3 v_normal;
layout(location = 0) out vec4 out_color;

layout(binding = 0) uniform UniformBufferObject {
    mat4 view;
    mat4 projection;
    vec4 light_direction;
    vec4 light_color;
} ubo;

void main() {
    vec3 normal = normalize(v_normal);
    vec3 light_dir = normalize(-ubo.light_direction.xyz);
    float diffuse = max(dot(normal, light_dir), 0.0);
    vec3 ambient = vec3(0.18);
    vec3 lighting = ambient + ubo.light_color.rgb * diffuse;
    out_color = vec4(v_color * lighting, 1.0);
}
