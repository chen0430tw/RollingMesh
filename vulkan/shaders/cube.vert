#version 450

// RME cube/level vertex shader.
// Emits: world inward normal, base color, position gradient, uv, world position.

layout(location = 0) in vec3 inPos;
layout(location = 1) in vec3 inNormal;   // RME stores INWARD face normals
layout(location = 2) in vec3 inColor;
layout(location = 3) in vec2 inUV;

layout(push_constant) uniform PushConstants {
    mat4 mvp;
    mat4 model;
    vec4 params;     // x=shading mode, y=brightness (page fade), z/w spare
    vec4 lightPos;   // xyz = point-light world position
    vec4 eyePos;     // xyz = camera world position
} pc;

layout(location = 0) out vec3 vNormal;
layout(location = 1) out vec3 vColor;
layout(location = 2) out vec3 vGrad;
layout(location = 3) out vec2 vUV;
layout(location = 4) out vec3 vWorldPos;

void main() {
    vec4 clip = pc.mvp * vec4(inPos, 1.0);
    clip.y = -clip.y;                 // D3D-style proj -> Vulkan NDC Y-flip
    gl_Position = clip;

    vNormal   = mat3(pc.model) * inNormal;
    vColor    = inColor;
    vGrad     = inPos * 0.5 + 0.5;     // [-1,1] -> [0,1] rainbow by position
    vUV       = inUV;
    vWorldPos = (pc.model * vec4(inPos, 1.0)).xyz;
}
