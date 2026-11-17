Texture2D<float4> source:register(t0);
SamplerState linearSampler:register(s8);
struct Params{float4 uvScale;};
#ifdef RME_VULKAN
[[vk::push_constant]] ConstantBuffer<Params> pc;
#else
ConstantBuffer<Params> pc:register(b0);
#endif
struct Output{float4 pos:SV_Position;float2 uv:TEXCOORD0;};
Output VSMain(uint id:SV_VertexID){Output o;o.uv=float2((id<<1)&2,id&2);o.pos=float4(o.uv*float2(2,-2)+float2(-1,1),0,1);return o;}
float4 PSMain(Output v):SV_Target{float2 uv=(v.uv-.5)*pc.uvScale.xy+.5;if(any(uv<0)||any(uv>1))return float4(.025,.025,.03,1);return float4(source.Sample(linearSampler,uv).rgb,1);}
