// Background image behind the scene: fills the view (cropped to keep its aspect) and is
// written so that it shows unchanged after the tone map (c / (1 + c), gamma 2.2).
struct Constants{float4 scale;};
#ifdef RME_VULKAN
[[vk::push_constant]] ConstantBuffer<Constants> pc;
#else
ConstantBuffer<Constants> pc:register(b0);
#endif
Texture2D<float4> source:register(t0);SamplerState linearSampler:register(s8);
struct Output{float4 pos:SV_Position;float2 uv:TEXCOORD0;};
Output VSMain(uint id:SV_VertexID){Output o;o.uv=float2((id<<1)&2,id&2);o.pos=float4(o.uv*float2(2,-2)+float2(-1,1),0,1);return o;}
float4 PSMain(Output v):SV_Target{float2 uv=.5+(v.uv-.5)*pc.scale.xy;float3 s=source.SampleLevel(linearSampler,uv,0).rgb;
 float3 x=min(pow(saturate(s),2.2),.985);return float4(x/(1-x),1);}
