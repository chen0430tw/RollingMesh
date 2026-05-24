#version 450

// Flat dark outline color (slightly cool, not pure black — reads softer).
layout(location = 0) out vec4 outColor;

void main() {
    outColor = vec4(0.04, 0.04, 0.06, 1.0);
}
