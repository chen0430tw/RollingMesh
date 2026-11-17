struct Particle {float4 positionAge;float4 velocityLife;float4 shape;float4 contact;};
StructuredBuffer<Particle> particles:register(t3);
struct Params {float4x4 vp;float4 right,up,eye,mode;};
#ifdef RME_VULKAN
[[vk::push_constant]] ConstantBuffer<Params> pc;
#else
ConstantBuffer<Params> pc:register(b0);
#endif
struct Output {float4 position:SV_Position;float2 uv:TEXCOORD0;float4 color:COLOR0;nointerpolation uint type:TEXCOORD1;};
Output VSMain(uint vertex:SV_VertexID,uint instance:SV_InstanceID){Particle p=particles[instance];Output o=(Output)0;o.position=float4(0,0,-1,1);o.type=(uint)p.shape.y;
 if(p.velocityLife.w<=0||p.positionAge.w>=p.velocityLife.w||(pc.mode.x>1.5)!=(o.type==2))return o;
 const float2 corners[6]={float2(-1,-1),float2(1,-1),float2(-1,1),float2(-1,1),float2(1,-1),float2(1,1)};float2 corner=corners[vertex];o.uv=corner;float t=saturate(p.positionAge.w/p.velocityLife.w),size=p.shape.x;
 float3 x=pc.right.xyz,y=pc.up.xyz;
 if(o.type==2){size*=1+2*t;o.color=float4(.16,.18,.22,.13*(1-t)*smoothstep(0,.15,t));}
 else {float2 velocity=float2(dot(p.velocityLife.xyz,x),dot(p.velocityLife.xyz,y));float speed=length(velocity);float2 along=speed>.001?velocity/speed:float2(0,1);float3 axis=x*along.x+y*along.y;x=x*along.y-y*along.x;y=axis*(1+min(speed*.2,2));o.color=float4(lerp(float3(7,4.8,1.8),float3(1.9,.18,.015),t),pow(1-t,1.3));}
 if(pc.mode.y>.5&&p.contact.x>0)o.color.rgb=p.contact.y>0?float3(5,0,5):float3(.1,4,5);
 float3 world=p.positionAge.xyz+(x*corner.x+y*corner.y)*size;o.position=mul(pc.vp,float4(world,1));return o;
}
float4 PSMain(Output v):SV_Target {float radius=length(v.uv);clip(1-radius);float falloff=pow(saturate(1-radius*radius),v.type==2?2:1.3);if(v.type==2)return float4(v.color.rgb,v.color.a*falloff);return float4(v.color.rgb*v.color.a*falloff,0);}
