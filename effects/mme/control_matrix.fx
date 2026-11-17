#include "screen.fxsub"
float4x4 Bone:CONTROLOBJECT<string name="triangle.pmx";string item="root";>;
bool Visible:CONTROLOBJECT<string name="triangle.pmx";>;
texture Scene:RENDERCOLORTARGET<float2 ViewportRatio={1,1};string Format="A8R8G8B8";>;
float4 Color(float2 uv:TEXCOORD0):COLOR{return float4(Bone._11/1.8,Bone._41,Visible?1:0,1);}
technique Main<string Script="RenderColorTarget=Scene;ScriptExternal=Color;Pass=Color;";>{pass Color<string Script="RenderColorTarget=;Draw=Buffer;";>{ZEnable=false;ZWriteEnable=false;VertexShader=compile vs_3_0 ScreenVS();PixelShader=compile ps_3_0 Color();}}
