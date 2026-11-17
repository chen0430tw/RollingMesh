#include "ray_gbuffer_layout.fxsub"
float4x4 WVP:WORLDVIEWPROJECTION;
float4 Diffuse:DIFFUSE<string Object="Geometry";>;
float Control:CONTROLOBJECT<string name="ray_controller.pmx";string item="SunLight+";>;
float Morph:CONTROLOBJECT<string name="(self)";string item="smile";>;
float Owner:CONTROLOBJECT<string name="(OffscreenOwner)";string item="Tint";>;
texture Atlas:MATERIALTEXTURE;
shared texture Normal:RENDERCOLORTARGET;
shared texture Position:RENDERCOLORTARGET;
shared texture Albedo:RENDERCOLORTARGET;
sampler AtlasSampler=sampler_state{texture=<Atlas>;MinFilter=LINEAR;MagFilter=LINEAR;MipFilter=NONE;AddressU=WRAP;AddressV=WRAP;};
struct VSOutput {float4 position:POSITION;float2 uv:TEXCOORD0;float3 normal:TEXCOORD1;float3 world:TEXCOORD2;};
VSOutput ObjectVS(float4 p:POSITION,float3 n:NORMAL,float2 uv:TEXCOORD0){VSOutput o;o.position=mul(p,WVP);o.uv=uv;o.normal=n;o.world=p.xyz;return o;}
GbufferParam Geometry(VSOutput v){float4 c=tex2D(AtlasSampler,v.uv)*Diffuse;clip(c.a-.003);GbufferParam g;g.buffer1=float4(saturate(c.rgb*(.5+Control*.5)+float3(Morph,Owner,0)*.2),1);g.buffer2=float4(normalize(v.normal)*.5+.5,1);g.buffer3=float4(v.world*.1+.5,1);g.buffer4=float4(c.rgb,1);return g;}
technique Main<string MMDPass="object";>{pass Geometry<string Script="RenderColorTarget1=Normal;RenderColorTarget2=Position;RenderColorTarget3=Albedo;Draw=Geometry;";>{ZEnable=true;ZWriteEnable=true;AlphaBlendEnable=false;VertexShader=compile vs_3_0 ObjectVS();PixelShader=compile ps_3_0 Geometry();}}
