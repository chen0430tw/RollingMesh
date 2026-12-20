// AVG layer: a straight-alpha image blended over the finished frame.
Texture2D<float4> source:register(t0);
SamplerState linearSampler:register(s8);
struct Output{float4 pos:SV_Position;float2 uv:TEXCOORD0;};
Output VSMain(uint id:SV_VertexID){Output o;o.uv=float2((id<<1)&2,id&2);o.pos=float4(o.uv*float2(2,-2)+float2(-1,1),0,1);return o;}
float4 PSMain(Output v):SV_Target{float4 s=source.Sample(linearSampler,v.uv);
#ifdef CEL_HDR
// 赛璐璐吃撮影: the drawing joins the scene before the 撮影 pass, so it has to be put back into
// the scene's HDR space first — undo the display gamma, then the tonemap's Reinhard curve. With
// 撮影 off the drawing comes out of the tonemap exactly as it was painted.
float3 lit=min(pow(max(s.rgb,0),2.2),0.995);s.rgb=lit/max(1e-3,1-lit);
#endif
return s;}
