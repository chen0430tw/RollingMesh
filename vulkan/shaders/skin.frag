#version 450

// Flat-lit fill for the skinning demo mesh (no textures — it's a rig test).
layout(location = 0) in vec3 vNormal;
layout(location = 0) out vec4 outColor;

void main() {
    vec3  N = normalize(vNormal);
    float l = max(dot(N, normalize(vec3(0.4, 0.7, 0.5))), 0.0);
    vec3  base = vec3(0.90, 0.45, 0.32);               // warm orange so it reads against the room
    outColor = vec4(base * (0.30 + 0.70 * l), 1.0);
}
