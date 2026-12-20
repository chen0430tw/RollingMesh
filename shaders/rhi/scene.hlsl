// anime: the material's own RollingAnime 色指定 — packed shadow colour, packed border and
// highlight (0 = the project's), and its ink palette slot (0 = the project's line colour).
struct Constants {float4x4 mvp;float4 tint;float4 eye;float4 material;float4 anime;};
#ifdef RME_VULKAN
[[vk::push_constant]] ConstantBuffer<Constants> pc;
#else
ConstantBuffer<Constants> pc:register(b0);
#endif
Texture2D<float4> albedo:register(t0);SamplerState linearSampler:register(s8);
struct Input {float3 pos:POSITION;float3 normal:NORMAL;float4 color:COLOR;float2 uv:TEXCOORD0;};
struct Output {float4 pos:SV_Position;float3 world:WORLD;float3 normal:NORMAL;float4 color:COLOR;float2 uv:TEXCOORD0;};
Output VSMain(Input v,uint instance:SV_InstanceID){Output o;o.world=v.pos;o.pos=mul(pc.mvp,float4(v.pos,1));o.normal=v.normal;o.color=v.color;o.uv=v.uv;return o;}
float3 sky(float3 d){return lerp(float3(.68,.77,.9),float3(.13,.29,.61),pow(saturate(d.y),.6));}
float4 PSMain(Output v):SV_Target {float3 a=albedo.Sample(linearSampler,v.uv).rgb*v.color.rgb*pc.tint.rgb;if(pc.material.w>.5)return float4(a,1);float3 n=normalize(-v.normal);float ndl=dot(n,normalize(float3(.35,.55,.45)));float3 view=normalize(pc.eye.xyz-v.world);float3 c;if(pc.material.z>0.5)c=a*lerp(float3(.5,.48,.62),float3(1,1,1),smoothstep(.0,.08,ndl));else {c=a*(.24+max(ndl,0)*.95);float3 r=reflect(-view,n);float f=.04+.96*pow(1-saturate(dot(n,view)),5);c+=sky(r)*lerp(f,.75,pc.material.x)*(1-pc.material.y*.65);}return float4(c,1);}
