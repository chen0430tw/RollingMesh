#include "lighting.hlsli"
#define PSMain LegacyPSMain
#include "scene.hlsl"
#undef PSMain
float4 PSMain(Output v):SV_Target{
 // RollingAnime onion skin: a ghost is a flat tint drawn on every other pixel (half see-through).
 if(pc.material.w>1.5){uint2 q=uint2(v.pos.xy);if(((q.x^q.y)&1u)!=0)discard;return float4(pc.tint.rgb,1);}
 float3 a=albedo.Sample(linearSampler,v.uv).rgb*v.color.rgb*pc.tint.rgb;if(pc.material.w>.5)return float4(a,1);float3 n=normalize(-v.normal),V=normalize(pc.eye.xyz-v.world);
 // Its own 色指定 when the material brings one; its ink slot goes out in the alpha, where the
 // AO composite picks the line colour up (slot 0 = the project's, which keeps alpha at 1).
 bool own=pc.anime.y>0;float shade=own?pc.anime.x:lighting.counts.z,shape=own?pc.anime.y:lighting.counts.w;
 return float4(illuminate(a,n,V,v.world,pc.material.x,pc.material.y,pc.material.z>.5,shade,shape),1-pc.anime.z/255.0);}
