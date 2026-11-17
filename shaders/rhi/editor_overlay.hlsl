struct Params {float4 rect;};
#ifdef RME_VULKAN
[[vk::push_constant]] ConstantBuffer<Params> pc;
#else
ConstantBuffer<Params> pc:register(b0);
#endif
struct Output {float4 pos:SV_Position;float2 uv:TEXCOORD0;};
Output VSMain(uint id:SV_VertexID){float2 corners[6]={float2(0,0),float2(1,0),float2(0,1),float2(0,1),float2(1,0),float2(1,1)};Output o;o.uv=corners[id];float2 p=lerp(pc.rect.xy,pc.rect.zw,o.uv);o.pos=float4(p*float2(2,-2)+float2(-1,1),0,1);return o;}
float4 PSMain(Output v):SV_Target {float2 edge=min(v.uv,1-v.uv)/max(fwidth(v.uv),float2(1e-6,1e-6));if(min(edge.x,edge.y)>2)discard;return float4(.05,.9,1,1);}
