#include "screen.fxsub"
#include "ray_gbuffer_layout.fxsub"
texture Scene:RENDERCOLORTARGET <float2 ViewportRatio={1,1};string Format="A8R8G8B8";>;
texture A:RENDERCOLORTARGET <float2 ViewportRatio={1,1};string Format="A8R8G8B8";>;
texture B:RENDERCOLORTARGET <float2 ViewportRatio={1,1};string Format="A8R8G8B8";>;
texture C:RENDERCOLORTARGET <float2 ViewportRatio={1,1};string Format="A8R8G8B8";>;
texture D:RENDERCOLORTARGET <float2 ViewportRatio={1,1};string Format="A8R8G8B8";>;
sampler SceneSampler=sampler_state{texture=<Scene>;MinFilter=POINT;MagFilter=POINT;MipFilter=NONE;AddressU=CLAMP;AddressV=CLAMP;};
sampler ASampler=sampler_state{texture=<A>;MinFilter=POINT;MagFilter=POINT;MipFilter=NONE;AddressU=CLAMP;AddressV=CLAMP;};
sampler BSampler=sampler_state{texture=<B>;MinFilter=POINT;MagFilter=POINT;MipFilter=NONE;AddressU=CLAMP;AddressV=CLAMP;};
sampler CSampler=sampler_state{texture=<C>;MinFilter=POINT;MagFilter=POINT;MipFilter=NONE;AddressU=CLAMP;AddressV=CLAMP;};
sampler DSampler=sampler_state{texture=<D>;MinFilter=POINT;MagFilter=POINT;MipFilter=NONE;AddressU=CLAMP;AddressV=CLAMP;};
GbufferParam Split(float2 uv:TEXCOORD0){float4 c=tex2D(SceneSampler,uv);GbufferParam g;g.buffer1=c;g.buffer2=float4(1-c.rgb,1);g.buffer3=float4(c.bgr,1);g.buffer4=float4(c.rgb*.5,1);return g;}
float4 Combine(float2 uv:TEXCOORD0):COLOR{return float4(tex2D(ASampler,uv).r,tex2D(BSampler,uv).g,tex2D(CSampler,uv).b+tex2D(DSampler,uv).b*.2,1);}
technique Main<string Script="RenderColorTarget=Scene;ScriptExternal=Color;RenderColorTarget0=A;RenderColorTarget1=B;RenderColorTarget2=C;RenderColorTarget3=D;Pass=Split;RenderColorTarget0=;RenderColorTarget1=;RenderColorTarget2=;RenderColorTarget3=;Pass=Combine;";>{
 pass Split<string Script="Draw=Buffer;";>{ZEnable=false;ZWriteEnable=false;VertexShader=compile vs_3_0 ScreenVS();PixelShader=compile ps_3_0 Split();}
 pass Combine<string Script="Draw=Buffer;";>{ZEnable=false;ZWriteEnable=false;VertexShader=compile vs_3_0 ScreenVS();PixelShader=compile ps_3_0 Combine();}
}
