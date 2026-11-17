#include "screen.fxsub"
texture Scene:RENDERCOLORTARGET<float2 ViewportRatio={1,1};string Format="A8R8G8B8";>;
texture Mask:OFFSCREENRENDERTARGET<float2 ViewportRatio={1,1};string Format="A8R8G8B8";float4 ClearColor={0,0,0,0};float ClearDepth=1;string DefaultEffect="self=hide;*controller*.pmx=hide;*.pmx=./gbuffer_object.fx;*.pmd=./gbuffer_object.fx;*=hide;";>;
shared texture Normal:RENDERCOLORTARGET<float2 ViewportRatio={1,1};string Format="A16B16G16R16F";>;
shared texture Position:RENDERCOLORTARGET<float2 ViewportRatio={1,1};string Format="A16B16G16R16F";>;
shared texture Albedo:RENDERCOLORTARGET<float2 ViewportRatio={1,1};string Format="A8R8G8B8";>;
float Exposure:CONTROLOBJECT<string name="ray_controller.pmx";string item="Exposure+";>;
sampler SceneSampler=sampler_state{texture=<Scene>;MinFilter=LINEAR;MagFilter=LINEAR;MipFilter=NONE;AddressU=CLAMP;AddressV=CLAMP;};
sampler MaskSampler=sampler_state{texture=<Mask>;MinFilter=LINEAR;MagFilter=LINEAR;MipFilter=NONE;AddressU=CLAMP;AddressV=CLAMP;};
sampler NormalSampler=sampler_state{texture=<Normal>;MinFilter=LINEAR;MagFilter=LINEAR;MipFilter=NONE;AddressU=CLAMP;AddressV=CLAMP;};
sampler PositionSampler=sampler_state{texture=<Position>;MinFilter=LINEAR;MagFilter=LINEAR;MipFilter=NONE;AddressU=CLAMP;AddressV=CLAMP;};
sampler AlbedoSampler=sampler_state{texture=<Albedo>;MinFilter=LINEAR;MagFilter=LINEAR;MipFilter=NONE;AddressU=CLAMP;AddressV=CLAMP;};
float4 Composite(float2 uv:TEXCOORD0):COLOR{float4 m=tex2D(MaskSampler,uv);float3 n=tex2D(NormalSampler,uv).rgb*2-1;float3 pos=tex2D(PositionSampler,uv).rgb;float3 albedo=tex2D(AlbedoSampler,uv).rgb;float3 scene=tex2D(SceneSampler,uv).rgb;float3 color=(m.rgb*.65+albedo*.25+pos*.1)*(.55+.45*saturate(dot(n,normalize(float3(.3,.6,.7)))));return float4(saturate(lerp(scene,color,m.a)*(1+Exposure)),1);}
technique Main<string Script="RenderColorTarget=Scene;ScriptExternal=Color;Pass=Composite;";>{pass Composite<string Script="RenderColorTarget=;Draw=Buffer;";>{ZEnable=false;ZWriteEnable=false;VertexShader=compile vs_3_0 ScreenVS();PixelShader=compile ps_3_0 Composite();}}
