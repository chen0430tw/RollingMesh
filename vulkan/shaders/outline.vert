#version 450

// Inverted-hull outline: expand each vertex outward along its normal, in world
// space (props are pre-baked to world). Paired with front-face culling so only
// the expanded back-faces show, forming a silhouette ring behind the real mesh.

layout(location = 0) in vec3 inPos;
layout(location = 1) in vec3 inNormal;   // RME stores INWARD normals
layout(location = 2) in vec3 inColor;
layout(location = 3) in vec2 inUV;

layout(push_constant) uniform PushConstants {
    mat4 mvp;
    mat4 model;
    vec4 params;     // x=mode, y=brightness, z=shadows, w=pbr
    vec4 lightPos;   // w = outline width (world units), reused for this pass
    vec4 eyePos;
    mat4 lightVP;
} pc;

void main() {
    float width = pc.lightPos.w;
    vec3 outward = -normalize(inNormal);          // inward -> outward
    vec4 clip = pc.mvp * vec4(inPos + outward * width, 1.0);
    clip.y = -clip.y;                             // match cube.vert's Vulkan Y-flip
    gl_Position = clip;
}
