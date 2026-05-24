#version 450

// RME cube/level fragment shader — debug/shading modes.
//   0: Lambert (vertex color)      1: position gradient (lit)
//   2: Normals RGB                 3: Depth
//   4: Textured (albedo)           5: Lit — point-light Blinn-Phong (specular)

layout(location = 0) in vec3 vNormal;
layout(location = 1) in vec3 vColor;
layout(location = 2) in vec3 vGrad;
layout(location = 3) in vec2 vUV;
layout(location = 4) in vec3 vWorldPos;

layout(set = 0, binding = 0) uniform sampler2D albedoTex;
layout(set = 0, binding = 1) uniform sampler2D shadowTex;

layout(push_constant) uniform PushConstants {
    mat4 mvp;
    mat4 model;
    vec4 params;     // x=shading mode, y=brightness (page fade), z=shadows on, w spare
    vec4 lightPos;   // xyz = point-light world position
    vec4 eyePos;     // xyz = camera world position
    mat4 lightVP;    // light view-proj for shadow lookup
} pc;

layout(location = 0) out vec4 outColor;

// PCF shadow factor: 1 = fully lit, 0 = fully shadowed.
float shadowFactor(vec3 worldPos, float ndl) {
    vec4 lc = pc.lightVP * vec4(worldPos, 1.0);
    lc.y = -lc.y;                          // match the shadow pass Y-flip
    vec3 ndc = lc.xyz / lc.w;
    vec2 uv = ndc.xy * 0.5 + 0.5;
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0 || ndc.z > 1.0) return 1.0;
    float bias = max(0.0025 * (1.0 - ndl), 0.0008);
    float lit = 0.0;
    vec2 texel = 1.0 / vec2(textureSize(shadowTex, 0));
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) {
            float d = texture(shadowTex, uv + vec2(x, y) * texel).r;
            lit += (ndc.z - bias <= d) ? 1.0 : 0.0;
        }
    return lit / 9.0;
}

void main() {
    int   mode       = int(pc.params.x + 0.5);
    float brightness = pc.params.y;

    vec3  N   = normalize(-vNormal);                  // inward -> outward
    vec3  L0  = normalize(vec3(0.45, 0.62, 0.65));    // fixed key light (debug modes)
    float lam = max(0.0, dot(N, L0));

    vec3 c;
    if (mode == 0) {
        c = vColor * (0.25 + 0.75 * lam);
    } else if (mode == 1) {
        c = vGrad * (0.45 + 0.55 * lam);
    } else if (mode == 2) {
        c = N * 0.5 + 0.5;
    } else if (mode == 3) {
        float d = pow(clamp(1.0 - gl_FragCoord.z, 0.0, 1.0), 0.35);
        c = vec3(d);
    } else if (mode == 4) {
        c = texture(albedoTex, vUV).rgb * (0.30 + 0.70 * lam);
    } else {
        // Mode 5: vertex-color lit. Mode 6: textured lit (albedo from albedoTex).
        vec3  albedo  = (mode >= 6) ? texture(albedoTex, vUV).rgb : vColor;
        vec3  toLight = pc.lightPos.xyz - vWorldPos;
        float dist    = length(toLight);
        vec3  L       = toLight / max(dist, 1e-4);
        vec3  V        = normalize(pc.eyePos.xyz - vWorldPos);
        vec3  H        = normalize(L + V);

        float diff  = max(dot(N, L), 0.0);
        float spec  = (diff > 0.0) ? pow(max(dot(N, H), 0.0), 56.0) : 0.0;
        float atten = 1.0 / (1.0 + 0.06 * dist + 0.018 * dist * dist);

        float sh = (pc.params.z > 0.5) ? shadowFactor(vWorldPos, diff) : 1.0;

        vec3 lightCol = vec3(1.0, 0.96, 0.88);
        vec3 ambient  = albedo * vec3(0.14, 0.15, 0.18);          // cool fill (unshadowed)
        vec3 lit      = (albedo * diff + vec3(0.9) * spec) * lightCol * atten * 3.0 * sh;
        c = ambient + lit;        // linear HDR; composite pass tonemaps + gamma
    }
    outColor = vec4(c * brightness, 1.0);
}
