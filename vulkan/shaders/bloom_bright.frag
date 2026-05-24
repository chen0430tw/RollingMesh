#version 450

// Bright-pass: keep only the part of the HDR scene above 1.0 (highlights /
// hot specular), softened. Runs at half resolution.
layout(location = 0) in  vec2 vUV;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D sceneTex;

void main() {
    vec3 c = texture(sceneTex, vUV).rgb;
    float lum = dot(c, vec3(0.2126, 0.7152, 0.0722));
    const float threshold = 1.0;
    vec3 bright = c * max(lum - threshold, 0.0) / max(lum, 1e-4);
    outColor = vec4(bright, 1.0);
}
