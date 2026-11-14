// Four-pass bloom and color grading; RME original effect, standard MME .fx syntax.
#include "screen.fxsub"
float Threshold < string UIWidget="slider"; float UIMin=0; float UIMax=1; > = .65;
float BloomStrength < string UIWidget="slider"; float UIMin=0; float UIMax=2; > = .5;
float Exposure = 1.05;
float Saturation = 1.1;
float Vignette = .3;
texture Scene:RENDERCOLORTARGET <float2 ViewportRatio={1,1};string Format="A8R8G8B8";>;
texture Bright:RENDERCOLORTARGET <float2 ViewportRatio={.5,.5};string Format="A16B16G16R16F";>;
texture BlurX:RENDERCOLORTARGET <float2 ViewportRatio={.5,.5};string Format="A16B16G16R16F";>;
texture BlurY:RENDERCOLORTARGET <float2 ViewportRatio={.5,.5};string Format="A16B16G16R16F";>;
sampler2D SceneSampler=sampler_state{texture=<Scene>;MinFilter=LINEAR;MagFilter=LINEAR;MipFilter=NONE;AddressU=CLAMP;AddressV=CLAMP;};
sampler2D BrightSampler=sampler_state{texture=<Bright>;MinFilter=LINEAR;MagFilter=LINEAR;MipFilter=NONE;AddressU=CLAMP;AddressV=CLAMP;};
sampler2D BlurXSampler=sampler_state{texture=<BlurX>;MinFilter=LINEAR;MagFilter=LINEAR;MipFilter=NONE;AddressU=CLAMP;AddressV=CLAMP;};
sampler2D BlurYSampler=sampler_state{texture=<BlurY>;MinFilter=LINEAR;MagFilter=LINEAR;MipFilter=NONE;AddressU=CLAMP;AddressV=CLAMP;};
float4 Extract(float2 uv:TEXCOORD0):COLOR {float3 c=tex2D(SceneSampler,uv).rgb;return float4(max(c-Threshold,0),1);}
float4 Horizontal(float2 uv:TEXCOORD0):COLOR {
 float2 dx=float2(2/ViewportSize.x,0);float3 c=tex2D(BrightSampler,uv).rgb*.227027;
 c+=(tex2D(BrightSampler,uv+dx*1.384615).rgb+tex2D(BrightSampler,uv-dx*1.384615).rgb)*.316216;
 c+=(tex2D(BrightSampler,uv+dx*3.230769).rgb+tex2D(BrightSampler,uv-dx*3.230769).rgb)*.070270;return float4(c,1);
}
float4 Vertical(float2 uv:TEXCOORD0):COLOR {
 float2 dy=float2(0,2/ViewportSize.y);float3 c=tex2D(BlurXSampler,uv).rgb*.227027;
 c+=(tex2D(BlurXSampler,uv+dy*1.384615).rgb+tex2D(BlurXSampler,uv-dy*1.384615).rgb)*.316216;
 c+=(tex2D(BlurXSampler,uv+dy*3.230769).rgb+tex2D(BlurXSampler,uv-dy*3.230769).rgb)*.070270;return float4(c,1);
}
float4 Combine(float2 uv:TEXCOORD0):COLOR {
 float3 base=tex2D(SceneSampler,uv).rgb;float3 glow=tex2D(BlurYSampler,uv).rgb;
 float3 c=(base+glow*BloomStrength)*Exposure;float luma=dot(c,float3(.2126,.7152,.0722));c=lerp(luma.xxx,c,Saturation);
 float2 d=uv*2-1;c*=1-Vignette*saturate(dot(d,d)*.5);return float4(saturate(c),1);
}
technique Main <string Script="RenderColorTarget=Scene;ClearSetColor=ClearColor;Clear=Color;ScriptExternal=Color;Pass=Extract;Pass=BlurHorizontal;Pass=BlurVertical;Pass=Combine;";> {
 pass Extract <string Script="RenderColorTarget=Bright;Draw=Buffer;";> {ZEnable=false;ZWriteEnable=false;VertexShader=compile vs_3_0 ScreenVS();PixelShader=compile ps_3_0 Extract();}
 pass BlurHorizontal <string Script="RenderColorTarget=BlurX;Draw=Buffer;";> {ZEnable=false;ZWriteEnable=false;VertexShader=compile vs_3_0 ScreenVS();PixelShader=compile ps_3_0 Horizontal();}
 pass BlurVertical <string Script="RenderColorTarget=BlurY;Draw=Buffer;";> {ZEnable=false;ZWriteEnable=false;VertexShader=compile vs_3_0 ScreenVS();PixelShader=compile ps_3_0 Vertical();}
 pass Combine <string Script="RenderColorTarget=;Draw=Buffer;";> {ZEnable=false;ZWriteEnable=false;VertexShader=compile vs_3_0 ScreenVS();PixelShader=compile ps_3_0 Combine();}
}
