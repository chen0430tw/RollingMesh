#version 450

// Depth-only shadow pass: render the level from the light's point of view.
// Same Y-flip as the main pass so the sampled UV/depth line up.

layout(location = 0) in vec3 inPos;

layout(push_constant) uniform ShadowPush {
    mat4 lightVP;
} pc;

void main() {
    vec4 clip = pc.lightVP * vec4(inPos, 1.0);
    clip.y = -clip.y;
    gl_Position = clip;
}
