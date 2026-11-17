#line 1 "D:\\RollingMesh\\shaders\\rhi\\fullscreen.hlsl"
Texture2D<float4> source:register(t0);SamplerState linearSampler:register(s8);
struct Output {float4 pos:SV_Position;float2 uv:TEXCOORD0;};
Output VSMain(uint id:SV_VertexID){Output o;o.uv=float2((id<<1)&2,id&2);o.pos=float4(o.uv*float2(2,-2)+float2(-1,1),0,1);return o;}
float4 PSMain(Output v):SV_Target {float3 c=source.Sample(linearSampler,v.uv).rgb;



return float4(c,1);}
