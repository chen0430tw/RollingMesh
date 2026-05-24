#version 450

// Samples the CPU-rendered HUD texture (RME BitmapFont drawn into an Image).
layout(set = 0, binding = 0) uniform sampler2D hudTex;

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

void main() {
    outColor = texture(hudTex, vUV);   // premultiplied-ish; alpha from the image
}
