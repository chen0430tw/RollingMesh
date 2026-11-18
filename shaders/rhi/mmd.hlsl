#ifdef RME_EDITOR_LIGHTS
#include "lighting.hlsli"
#endif
// MMD texture factor formulas follow Saba (c) benikabocha, MIT; see third_party/saba/LICENCE.
struct Constants {float4x4 mvp;float4 diffuse;float4 specular;float4 ambient;float4 params;float4 textureMul;float4 textureAdd;float4 sphereMul;float4 sphereAdd;float4 toonMul;float4 toonAdd;float4 eye;};
#ifdef RME_VULKAN
[[vk::push_constant]] ConstantBuffer<Constants> pc;
#else
ConstantBuffer<Constants> pc:register(b0);
#endif
Texture2D<float4> atlas:register(t0);Texture2D<float4> toonMap:register(t1);Texture2D<float4> sphereMap:register(t2);
SamplerState linearSampler:register(s8);
struct Input {float3 position:POSITION;float3 normal:NORMAL;float2 uv:TEXCOORD0;};
struct Output {float4 position:SV_Position;float3 world:WORLD;float3 normal:NORMAL;float2 uv:TEXCOORD0;};
Output VSMain(Input v){Output o;float3 p=v.position;if(pc.params.y>.5)p-=v.normal*pc.params.z;o.position=mul(pc.mvp,float4(p,1));o.world=p;o.normal=-v.normal;o.uv=v.uv;return o;}
float3 factors(float3 c,float4 mul,float4 add){c=lerp(float3(1,1,1),c*mul.rgb,mul.a);return saturate(c+(c-1)*add.a)+add.rgb;}
float4 PSMain(Output v,bool front:SV_IsFrontFace):SV_Target {
 float4 t=atlas.Sample(linearSampler,v.uv);float alpha=t.a*pc.diffuse.a;if(alpha<.003)discard;
 if(pc.params.y>.5)return float4(pc.diffuse.rgb,alpha);
 float3 N=normalize(v.normal);float3 L=normalize(float3(.35,.65,.7));float lam=saturate(dot(N,L)+.5);
 float3 color=saturate(pc.diffuse.rgb+pc.ambient.rgb)*factors(t.rgb,pc.textureMul,pc.textureAdd);
 float3 ramp=factors(toonMap.Sample(linearSampler,float2(.5,lam)).rgb,pc.toonMul,pc.toonAdd);color*=ramp;
 float3 V=normalize(pc.eye.xyz-v.world);
 if(pc.params.x>.5){float3 camera=normalize(pc.eye.xyz-float3(0,.9,0));float3 right=normalize(cross(float3(0,1,0),camera));float3 up=cross(camera,right);float2 uv=float2(dot(N,right)*.5+.5,.5-dot(N,up)*.5);float3 sphere=factors(sphereMap.Sample(linearSampler,uv).rgb,pc.sphereMul,pc.sphereAdd);if(pc.params.x<1.5)color*=sphere;else color+=sphere;}
 if(pc.specular.w>0)color+=pow(saturate(dot(N,normalize(V+L))),max(pc.specular.w,1))*pc.specular.rgb*.25;
#ifdef RME_EDITOR_LIGHTS
 float3 base=saturate(pc.diffuse.rgb+pc.ambient.rgb)*factors(t.rgb,pc.textureMul,pc.textureAdd);
 color*=illuminate(1.xxx,N,V,v.world,0,.65,true);
#endif
#ifdef RME_HDR
 return float4(max(color,0),alpha);
#else
 return float4(saturate(color),alpha);
#endif
}
