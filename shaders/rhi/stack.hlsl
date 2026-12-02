// 2.5D sprite stack: one horizontal quad per slice of a baked model, nearest-sampled
// from the slice atlas, cut where the slice is empty and darker toward the bottom.
struct Constants{float4x4 mvp;float4 place;float4 params;};   // place: position, yaw (degrees); params: scale, bottom shade
#ifdef RME_VULKAN
[[vk::push_constant]] ConstantBuffer<Constants> pc;
#else
ConstantBuffer<Constants> pc:register(b0);
#endif
Texture2D<float4> slices:register(t0);SamplerState pointSampler:register(s8);
struct Input{float3 pos:POSITION;float3 normal:NORMAL;float4 color:COLOR;float2 uv:TEXCOORD0;};
struct Output{float4 pos:SV_Position;float2 uv:TEXCOORD0;float shade:SHADE;};
Output VSMain(Input v){
  float r=radians(pc.place.w),c=cos(r),s=sin(r);float3 p=v.pos*pc.params.x;
  float3 w=float3(c*p.x+s*p.z,p.y,-s*p.x+c*p.z)+pc.place.xyz;
  Output o;o.pos=mul(pc.mvp,float4(w,1));o.uv=v.uv;o.shade=lerp(pc.params.y,1,v.color.r);return o;}
float4 PSMain(Output v):SV_Target{float4 t=slices.Sample(pointSampler,v.uv);clip(t.a-.5);return float4(t.rgb*v.shade,1);}
