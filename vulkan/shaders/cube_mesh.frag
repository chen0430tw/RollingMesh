#version 450

// Fragment shader for the mesh-shader path: meshlet color + simple Lambert.
layout(location = 0) in vec3 vN;
layout(location = 1) in vec3 vC;
layout(location = 0) out vec4 outColor;

void main() {
    vec3 N = normalize(-vN);                          // RME inward -> outward
    float lam = max(0.0, dot(N, normalize(vec3(0.45, 0.62, 0.65))));
    outColor = vec4(vC * (0.35 + 0.65 * lam), 1.0);
}
