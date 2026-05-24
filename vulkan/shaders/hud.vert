#version 450

// 2D HUD quad: generates a screen-space rectangle from gl_VertexIndex (6 verts)
// using a push-constant rect in NDC. No vertex buffer needed.

layout(push_constant) uniform HudPC {
    vec2 ndcMin;   // top-left in NDC
    vec2 ndcMax;   // bottom-right in NDC
} pc;

layout(location = 0) out vec2 vUV;

void main() {
    // Two triangles: (0,0)(1,0)(0,1) , (1,0)(1,1)(0,1)
    vec2 uvs[6] = vec2[6](
        vec2(0,0), vec2(1,0), vec2(0,1),
        vec2(1,0), vec2(1,1), vec2(0,1)
    );
    vec2 uv = uvs[gl_VertexIndex];
    vUV = uv;
    vec2 ndc = mix(pc.ndcMin, pc.ndcMax, uv);
    gl_Position = vec4(ndc, 0.0, 1.0);
}
