#version 450

// GPU linear-blend skinning: each vertex is transformed by up to 4 joint
// matrices weighted by inWeights, summed. Joint matrices (anim * inverseBind)
// are uploaded per-frame to the Joints UBO.

layout(location = 0) in vec3  inPos;
layout(location = 1) in vec3  inNormal;
layout(location = 2) in vec2  inUV;
layout(location = 3) in vec4  inWeights;
layout(location = 4) in uvec4 inJoints;

layout(set = 0, binding = 0) uniform Joints { mat4 m[64]; } joints;
layout(push_constant) uniform PC { mat4 mvp; } pc;     // camera viewProj (level)

layout(location = 0) out vec3 vNormal;
layout(location = 1) out vec2 vUV;

void main() {
    mat4 skin = inWeights.x * joints.m[inJoints.x]
              + inWeights.y * joints.m[inJoints.y]
              + inWeights.z * joints.m[inJoints.z]
              + inWeights.w * joints.m[inJoints.w];
    vec4 worldPos = skin * vec4(inPos, 1.0);
    vNormal = mat3(skin) * inNormal;
    vUV = inUV;
    vec4 clip = pc.mvp * worldPos;
    clip.y = -clip.y;                                  // match cube.vert's Vulkan Y-flip
    gl_Position = clip;
}
