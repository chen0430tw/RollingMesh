#include "screen.fxsub"
texture Scene:RENDERCOLORTARGET <float2 ViewportRatio={1,1};string Format="A8R8G8B8";>;
sampler2D SourceSampler=sampler_state{texture=<Scene>;MinFilter=LINEAR;MagFilter=LINEAR;MipFilter=NONE;AddressU=CLAMP;AddressV=CLAMP;};
float4 Invert(float2 uv:TEXCOORD0):COLOR {float4 c=tex2D(SourceSampler,uv);return float4(1-c.rgb,c.a);}
technique Main <string Script="RenderColorTarget=Scene;ScriptExternal=Color;Pass=Invert;";>{
 pass Invert <string Script="RenderColorTarget=;Draw=Buffer;";>{ZEnable=false;ZWriteEnable=false;VertexShader=compile vs_3_0 ScreenVS();PixelShader=compile ps_3_0 Invert();}
}
