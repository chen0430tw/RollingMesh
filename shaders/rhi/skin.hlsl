#define RME_SCENE_SHADOW 1
#include "lighting.hlsli"
struct Constants {float4x4 vp;float4 positionYaw;float4 eye;float4 color;float4 params;};
#ifdef RME_VULKAN
[[vk::push_constant]] ConstantBuffer<Constants> pc;
#else
ConstantBuffer<Constants> pc:register(b0);
#endif
cbuffer Pose:register(b1){float4x4 joints[256];}
Texture2D<float4> albedo:register(t0);SamplerState linearSampler:register(s8);
struct Input{float3 pos:POSITION;float3 normal:NORMAL;float2 uv:TEXCOORD0;float4 weights:WEIGHTS;uint4 indices:JOINTS;};
struct Output{float4 position:SV_Position;float3 world:WORLD;float3 normal:NORMAL;float2 uv:TEXCOORD0;};
float3 turn(float3 v){float s=sin(pc.positionYaw.w),c=cos(pc.positionYaw.w);return float3(c*v.x+s*v.z,v.y,-s*v.x+c*v.z);}
Output VSMain(Input v){float4 p=0;float3 n=0;float total=max(dot(v.weights,1.xxxx),1e-6);for(uint k=0;k<4;++k){float w=v.weights[k]/total;uint j=min(v.indices[k],255);p+=mul(joints[j],float4(v.pos,1))*w;n+=mul((float3x3)joints[j],v.normal)*w;}n=turn(n);n/=max(length(n),1e-6);Output o;o.world=turn(p.xyz)+pc.positionYaw.xyz+n*pc.params.w;o.position=mul(pc.vp,float4(o.world,1));o.normal=n;o.uv=v.uv;return o;}
float4 PSMain(Output v):SV_Target{float4 a=albedo.Sample(linearSampler,v.uv)*pc.color;if(a.a<pc.params.z)discard;if(pc.params.w>0)return float4(.018,.012,.025,1);float3 n=normalize(v.normal),V=normalize(pc.eye.xyz-v.world);return float4(illuminate(a.rgb,n,V,v.world,pc.params.x,pc.params.y,true),a.a);}
