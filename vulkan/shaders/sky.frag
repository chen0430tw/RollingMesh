#version 450

// Procedural sky background. Reconstructs a world-space view ray per pixel from
// inverse(viewProj) and shades it with an analytic Rayleigh-ish gradient + sun.
// Drawn first in the HDR scene pass (depth off); geometry draws over it.
//
// IMPORTANT: skyBase()/skySun()/SUN_DIR are duplicated in cube.frag so that metal
// reflections (IBL) match this visible sky exactly. Keep the two copies in sync.

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

layout(push_constant) uniform SkyPush {
    mat4 invVP;     // inverse(viewProj), D3D-style (before cube.vert's Vulkan Y-flip)
} pc;

const vec3 SUN_DIR = normalize(vec3(0.35, 0.55, 0.45));

vec3 skyBase(vec3 dir) {
    float up = clamp(dir.y, -1.0, 1.0);
    vec3 zenith  = vec3(0.16, 0.33, 0.66);
    vec3 horizon = vec3(0.66, 0.74, 0.85);
    float t = pow(clamp(1.0 - max(up, 0.0), 0.0, 1.0), 1.4);   // 0 at zenith -> 1 at horizon
    vec3 col = mix(zenith, horizon, t);
    if (up < 0.0) col = mix(col, vec3(0.20, 0.19, 0.18), clamp(-up * 2.0, 0.0, 1.0)); // ground haze
    return col;
}
vec3 skySun(vec3 dir) {
    float sd = max(dot(dir, SUN_DIR), 0.0);
    return vec3(1.0, 0.93, 0.78) * pow(sd, 400.0) * 9.0     // crisp disk (HDR -> blooms)
         + vec3(1.0, 0.82, 0.62) * pow(sd, 12.0)  * 0.30;   // soft glow
}
vec3 skyColor(vec3 dir) { return skyBase(dir) + skySun(dir); }

void main() {
    vec2 ndc = vUV * 2.0 - 1.0;
    ndc.y = -ndc.y;                                  // undo cube.vert's Vulkan Y-flip
    vec4 nr = pc.invVP * vec4(ndc, 0.0, 1.0);
    vec4 fr = pc.invVP * vec4(ndc, 1.0, 1.0);
    vec3 dir = normalize(fr.xyz / fr.w - nr.xyz / nr.w);
    outColor = vec4(skyColor(dir), 1.0);
}
