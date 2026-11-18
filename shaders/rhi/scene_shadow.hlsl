struct Constants{float4x4 vp;};
#ifdef RME_VULKAN
[[vk::push_constant]] ConstantBuffer<Constants> pc;
#else
ConstantBuffer<Constants> pc:register(b0);
#endif
Texture2D<float4> albedo:register(t0);SamplerState linearSampler:register(s8);
struct Input{float3 position:POSITION;float2 uv:TEXCOORD0;};struct Output{float4 position:SV_Position;float2 uv:TEXCOORD0;};
Output VSMain(Input v){Output o;o.position=mul(pc.vp,float4(v.position,1));o.uv=v.uv;return o;}
void PSMain(Output v){clip(albedo.Sample(linearSampler,v.uv).a-.003);}
