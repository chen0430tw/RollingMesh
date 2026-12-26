// AVG layer: a straight-alpha image blended over the finished frame.
Texture2D<float4> source:register(t0);
SamplerState linearSampler:register(s8);
struct Output{float4 pos:SV_Position;float2 uv:TEXCOORD0;};
Output VSMain(uint id:SV_VertexID){Output o;o.uv=float2((id<<1)&2,id&2);o.pos=float4(o.uv*float2(2,-2)+float2(-1,1),0,1);return o;}
#ifdef CEL_DEPTH
// 赛璐璐挡住 3D: where the drawing is opaque it hides whatever the scene put behind it, so it
// writes the nearest depth. The AO and ink-line pass then leaves that area alone instead of
// stroking the hidden geometry's edges onto the painting. Thin or transparent paint writes
// nothing, so the 3D behind it still gets its lines.
float PSMain(Output v):SV_Depth{clip(source.Sample(linearSampler,v.uv).a-0.9f);return 0;}
#else
float4 PSMain(Output v):SV_Target{float4 s=source.Sample(linearSampler,v.uv);
#ifdef CEL_HDR
// 赛璐璐吃撮影: the drawing joins the scene before the 撮影 pass, so it has to be put back into
// the scene's HDR space first — undo the display gamma, then the tonemap's Reinhard curve. The
// curve is vertical at white (1/(1-x)) while 8-bit paint is quantised exactly there, so the
// inverse is capped: the brightest paint sits where the scene's own highlights sit instead of
// hundreds of times above them, where it would bloom into a smear and read as noise. Paint
// above sRGB 251 all lands on the cap, which the tonemap gives back as 251.
float3 lit=pow(max(s.rgb,0),2.2);s.rgb=min(lit/max(.03f,1-lit),32);
#endif
return s;}
#endif
