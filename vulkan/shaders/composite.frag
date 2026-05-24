#version 450

// Composite: HDR scene + bloom -> Reinhard tonemap -> gamma -> swapchain (LDR).
layout(location = 0) in  vec2 vUV;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D sceneTex;
layout(set = 0, binding = 1) uniform sampler2D bloomTex;
layout(push_constant) uniform P { vec4 params; } pc;   // x = bloom strength

void main() {
    vec3 hdr   = texture(sceneTex, vUV).rgb;
    vec3 bloom = texture(bloomTex, vUV).rgb;
    vec3 c = hdr + bloom * pc.params.x;
    c = c / (c + vec3(1.0));            // Reinhard tonemap
    c = pow(c, vec3(1.0 / 2.2));        // gamma
    outColor = vec4(c, 1.0);
}
