#version 450

// Separable 9-tap Gaussian blur. pc.dir = (texel, 0) horizontal or (0, texel) vertical.
layout(location = 0) in  vec2 vUV;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D srcTex;
layout(push_constant) uniform P { vec4 dir; } pc;   // xy = blur step in UV

void main() {
    float w[5] = float[](0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216);
    vec3 c = texture(srcTex, vUV).rgb * w[0];
    for (int i = 1; i < 5; ++i) {
        c += texture(srcTex, vUV + pc.dir.xy * float(i)).rgb * w[i];
        c += texture(srcTex, vUV - pc.dir.xy * float(i)).rgb * w[i];
    }
    outColor = vec4(c, 1.0);
}
