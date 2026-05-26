#version 450

// Textured + flat-lit skinned mesh. Base color from the glTF material's
// base-color texture (sRGB); falls back to a flat tint when untextured.
layout(location = 0) in vec3 vNormal;
layout(location = 1) in vec2 vUV;
layout(location = 0) out vec4 outColor;

layout(set = 1, binding = 0) uniform sampler2D albedoTex;

void main() {
    vec3  albedo = texture(albedoTex, vUV).rgb;
    vec3  N = normalize(vNormal);
    float l = max(dot(N, normalize(vec3(0.4, 0.7, 0.5))), 0.0);
    outColor = vec4(albedo * (0.35 + 0.65 * l), 1.0);
}
