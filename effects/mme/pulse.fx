#include "screen.fxsub"
float Time:TIME;
float Delta:ELAPSEDTIME;
float Speed=1;
texture Scene:RENDERCOLORTARGET <float2 ViewportRatio={1,1};string Format="A8R8G8B8";>;
sampler2D SourceSampler=sampler_state{texture=<Scene>;MinFilter=LINEAR;MagFilter=LINEAR;MipFilter=NONE;AddressU=CLAMP;AddressV=CLAMP;};
float4 Pulse(float2 uv:TEXCOORD0):COLOR {float4 c=tex2D(SourceSampler,uv);return float4(c.rgb*(.65+.3*sin(Time*Speed)+Delta),c.a);}
technique Main <string Script="RenderColorTarget=Scene;ScriptExternal=Color;Pass=Pulse;";>{
 pass Pulse <string Script="RenderColorTarget=;Draw=Buffer;";>{ZEnable=false;ZWriteEnable=false;VertexShader=compile vs_3_0 ScreenVS();PixelShader=compile ps_3_0 Pulse();}
}
