#include "lighting.hlsli"
#define PSMain LegacyPSMain
#include "scene.hlsl"
#undef PSMain
float4 PSMain(Output v):SV_Target{float3 a=albedo.Sample(linearSampler,v.uv).rgb*v.color.rgb*pc.tint.rgb;if(pc.material.w>.5)return float4(a,1);float3 n=normalize(-v.normal),V=normalize(pc.eye.xyz-v.world);return float4(illuminate(a,n,V,v.world,pc.material.x,pc.material.y,pc.material.z>.5),1);}
