// RME original object-effect fixture using MME material/camera/light semantics.
float Script:STANDARDSGLOBAL <string ScriptClass="object";string ScriptOrder="standard";string ScriptOutput="color";> = .8;
float4x4 WVP:WORLDVIEWPROJECTION;
float4 Diffuse:DIFFUSE <string Object="Geometry";>;
float4 Ambient:AMBIENT <string Object="Geometry";>;
float3 LightDirection:DIRECTION <string Object="Light";>;
float3 CameraPosition:POSITION <string Object="Camera";>;
float RimStrength=.4;
float4 RimColor=float4(.3,.65,1,1);
float ShadowLevel=.65;
texture Atlas:MATERIALTEXTURE;
sampler2D AtlasSampler=sampler_state {texture=<Atlas>;MinFilter=LINEAR;MagFilter=LINEAR;MipFilter=NONE;AddressU=WRAP;AddressV=WRAP;};
struct VSOutput {float4 position:POSITION;float2 uv:TEXCOORD0;float3 normal:TEXCOORD1;float3 world:TEXCOORD2;};
VSOutput ObjectVS(float4 position:POSITION,float3 normal:NORMAL,float2 uv:TEXCOORD0){VSOutput o;o.position=mul(position,WVP);o.uv=uv;o.normal=normal;o.world=position.xyz;return o;}
float4 ObjectPS(VSOutput v):COLOR {
 float4 t=tex2D(AtlasSampler,v.uv);clip(t.a*Diffuse.a-.003);
 float3 N=normalize(v.normal),V=normalize(CameraPosition-v.world),L=normalize(-LightDirection);
 float shade=lerp(ShadowLevel,1,smoothstep(.15,.2,dot(N,L)));
 float rim=pow(1-saturate(dot(N,V)),4)*RimStrength;
 float3 c=t.rgb*saturate(Diffuse.rgb+Ambient.rgb)*shade+RimColor.rgb*rim;
 return float4(saturate(c),t.a*Diffuse.a);
}
technique Main <string MMDPass="object";> {pass P0{ZEnable=true;ZWriteEnable=true;AlphaBlendEnable=true;VertexShader=compile vs_3_0 ObjectVS();PixelShader=compile ps_3_0 ObjectPS();}}
