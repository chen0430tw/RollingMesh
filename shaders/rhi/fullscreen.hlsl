Texture2D<float4> source:register(t0);SamplerState linearSampler:register(s8);
struct Output {float4 pos:SV_Position;float2 uv:TEXCOORD0;};
Output VSMain(uint id:SV_VertexID){Output o;o.uv=float2((id<<1)&2,id&2);o.pos=float4(o.uv*float2(2,-2)+float2(-1,1),0,1);return o;}
float4 PSMain(Output v):SV_Target {float4 s=source.Sample(linearSampler,v.uv);float3 c=s.rgb;
#ifdef TONEMAP
// Alpha goes through: RollingAnime's layer export renders transparent colour / line layers.
c=pow(max(c,0)/(1+max(c,0)),1/2.2);return float4(c,s.a);
#endif
return float4(c,1);}
