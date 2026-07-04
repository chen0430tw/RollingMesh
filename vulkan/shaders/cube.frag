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
layout(set = 0, binding = 2) uniform sampler2D lightTex;   // GIMI/Genshin LightMap (cel mode 7)

layout(push_constant) uniform PushConstants {
    mat4 mvp;
    mat4 model;
    vec4 params;     // x=shading mode, y=brightness (page fade), z=shadows on, w spare
    vec4 lightPos;   // xyz = point-light world position
    vec4 eyePos;     // xyz = camera world position
    mat4 lightVP;    // light view-proj for shadow lookup
} pc;

layout(location = 0) out vec4 outColor;

// --- Procedural sky model (MUST match shaders/sky.frag) ---------------------
// Sampled here as the IBL environment so metal reflections match the visible sky.
const vec3 SUN_DIR = normalize(vec3(0.35, 0.55, 0.45));
vec3 skyBase(vec3 dir) {
    float up = clamp(dir.y, -1.0, 1.0);
    vec3 zenith  = vec3(0.16, 0.33, 0.66);
    vec3 horizon = vec3(0.66, 0.74, 0.85);
    float t = pow(clamp(1.0 - max(up, 0.0), 0.0, 1.0), 1.4);
    vec3 col = mix(zenith, horizon, t);
    if (up < 0.0) col = mix(col, vec3(0.20, 0.19, 0.18), clamp(-up * 2.0, 0.0, 1.0));
    return col;
}
vec3 skySun(vec3 dir) {
    float sd = max(dot(dir, SUN_DIR), 0.0);
    return vec3(1.0, 0.93, 0.78) * pow(sd, 400.0) * 9.0
         + vec3(1.0, 0.82, 0.62) * pow(sd, 12.0)  * 0.30;
}
vec3 skyColor(vec3 dir) { return skyBase(dir) + skySun(dir); }
// ---------------------------------------------------------------------------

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
    } else if (mode == 7) {
        // --- Anime cel / 赛璐璐 with Genshin LightMap (HoYo NPR) ---
        //   LightMap: r = specular intensity, g = diffuse-shadow/AO control,
        //   b = specular smoothness. Diffuse alpha is a mask (ignored).
        vec3 albedo = texture(albedoTex, vUV).rgb;
        vec4 lm     = texture(lightTex, vUV);
        // Anime "pop": diffuse is low-saturation (ramp color lives in-shader), so boost it.
        float luma = dot(albedo, vec3(0.299, 0.587, 0.114));
        albedo = clamp(mix(vec3(luma), albedo, 1.45), 0.0, 1.0);

        vec3  V   = normalize(pc.eyePos.xyz - vWorldPos);
        vec3  L   = SUN_DIR;                                  // stable key (the sky sun)
        vec3  H   = normalize(L + V);
        float ndl = dot(N, L);
        float hl  = ndl * 0.5 + 0.5;                          // half-lambert wrap
        float sh  = (pc.params.z > 0.5) ? shadowFactor(vWorldPos, max(ndl, 0.0)) : 1.0;
        // LightMap.g shifts the terminator: low g (creases/undersides) stay shadowed,
        // high g catches light easily — this is what gives the flat model its form.
        float hlB  = hl + (lm.g - 0.5) * 0.75;
        float band = smoothstep(0.46, 0.54, hlB) * mix(0.55, 1.0, sh);
        // colored cel ramp: cool, slightly desaturated core shadow -> full-lit diffuse
        vec3  shadowCol = albedo * vec3(0.50, 0.48, 0.62);
        vec3  c0 = mix(shadowCol, albedo, band);
        // anime specular: sharp highlight, gated by lm.r, sharpness from lm.b
        float spec = pow(max(dot(N, H), 0.0), mix(16.0, 110.0, lm.b)) * lm.r * band;
        // tight rim + faint sky ambient (so shadows aren't dead)
        float rim  = pow(1.0 - max(dot(N, V), 0.0), 5.0) * 0.22;
        c = c0
          + vec3(1.0, 0.97, 0.90) * spec * 0.8
          + albedo * skyBase(N) * 0.10
          + vec3(0.70, 0.78, 0.95) * rim;
    } else {
        // Lit (mode 5 = vertex color, mode 6 = textured). PBR when params.w>0.5,
        // else Blinn-Phong. metallic = lightPos.w, roughness = eyePos.w.
        vec3  albedo  = (mode >= 6) ? texture(albedoTex, vUV).rgb * vColor : vColor;
        vec3  toLight = pc.lightPos.xyz - vWorldPos;
        float dist    = length(toLight);
        vec3  L       = toLight / max(dist, 1e-4);
        vec3  V       = normalize(pc.eyePos.xyz - vWorldPos);
        vec3  H       = normalize(L + V);
        float ndl     = max(dot(N, L), 0.0);
        float atten   = 1.0 / (1.0 + 0.06 * dist + 0.018 * dist * dist);
        // Sun (directional key, shadowed by the sun-aligned shadow map).
        vec3  sunL = SUN_DIR;
        float sunNdL = max(dot(N, sunL), 0.0);
        vec3  sunH = normalize(sunL + V);
        // Shadow map now represents the sun; used only for the sun term.
        float sh      = (pc.params.z > 0.5) ? shadowFactor(vWorldPos, sunNdL) : 1.0;
        vec3  lightCol = vec3(1.0, 0.96, 0.88) * 2.0;                   // point light -> unshadowed fill
        vec3  sunCol   = vec3(1.00, 0.96, 0.85) * 3.5;                  // warm daylight key

        if (pc.params.w > 0.5) {
            // --- Physically-based (Cook-Torrance GGX) + procedural-env IBL ---
            float metallic = clamp(pc.lightPos.w, 0.0, 1.0);
            float rough    = clamp(pc.eyePos.w, 0.04, 1.0);
            float ndv = max(dot(N, V), 1e-4), ndh = max(dot(N, H), 0.0), vdh = max(dot(V, H), 0.0);
            vec3  F0  = mix(vec3(0.04), albedo, metallic);
            float a = rough*rough, a2 = a*a;
            float dn = ndh*ndh*(a2 - 1.0) + 1.0;
            float NDF = a2 / (3.14159265 * dn * dn);
            float k = (rough + 1.0); k = k*k/8.0;
            float G = (ndv/(ndv*(1.0-k)+k)) * (ndl/(ndl*(1.0-k)+k));
            vec3  F = F0 + (1.0 - F0) * pow(1.0 - vdh, 5.0);
            vec3  spec = (NDF * G * F) / (4.0 * ndv * ndl + 1e-4);
            vec3  kd = (1.0 - F) * (1.0 - metallic);
            vec3  Lo = (kd * albedo / 3.14159265 + spec) * lightCol * ndl * atten;
            // Sun key: full GGX with SUN_DIR (shadowed).
            float sunNdH = max(dot(N, sunH), 0.0), sunVdH = max(dot(V, sunH), 0.0);
            float sunDn  = sunNdH*sunNdH*(a2 - 1.0) + 1.0;
            float sunNDF = a2 / (3.14159265 * sunDn * sunDn);
            float sunG   = (ndv/(ndv*(1.0-k)+k)) * (sunNdL/(sunNdL*(1.0-k)+k+1e-4));
            vec3  sunF   = F0 + (1.0 - F0) * pow(1.0 - sunVdH, 5.0);
            vec3  sunSpec= (sunNDF * sunG * sunF) / (4.0 * ndv * max(sunNdL, 1e-4));
            vec3  sunKd  = (1.0 - sunF) * (1.0 - metallic);
            Lo += (sunKd * albedo / 3.14159265 + sunSpec) * sunCol * sunNdL * sh;
            // Procedural environment: the SAME sky the background pass draws, so
            // metal reflects what you actually see. R = specular (gradient + sun),
            // N = diffuse irradiance (gradient only, dimmed; sun's diffuse is the point light).
            vec3 R   = reflect(-V, N);
            vec3 sky = skyColor(R);
            vec3 irr = skyBase(N) * 0.55;
            vec3 Fa  = F0 + (max(vec3(1.0 - rough), F0) - F0) * pow(1.0 - ndv, 5.0);
            vec3 amb = (1.0 - Fa)*(1.0 - metallic) * albedo * irr + Fa * sky;
            c = amb + Lo;
        } else {
            // --- Blinn-Phong (legacy / "no PBR" comparison baseline) ---
            float spec    = (ndl    > 0.0) ? pow(max(dot(N, H),    0.0), 56.0) : 0.0;
            float sunSpec = (sunNdL > 0.0) ? pow(max(dot(N, sunH), 0.0), 56.0) : 0.0;
            vec3  ambient = albedo * vec3(0.14, 0.15, 0.18);
            vec3  fill    = (albedo * ndl    + vec3(0.9) * spec)    * lightCol * atten;
            vec3  key     = (albedo * sunNdL + vec3(0.9) * sunSpec) * sunCol   * sh;
            c = ambient + fill + key;
        }
    }
    outColor = vec4(c * brightness, 1.0);
}
