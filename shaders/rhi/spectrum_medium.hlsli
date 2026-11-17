struct MediumLight {float4 position;float4 direction;float4 color;};
struct MediumLighting {float4 counts;MediumLight lights[8];};
struct FieldParticle {float4 position;float4 shape;};
struct MediumData {float4x4 vp;float4x4 inv;float4 eye;float4 minimum;float4 maximum;float4 optics;float4 config;float4 absorption;float4 metrics;MediumLighting lighting;FieldParticle particles[64];};
ConstantBuffer<MediumData> medium:register(b4);
