// Original RME implementation, inspired by Epic's public Niagara Sparks workflow.
struct Particle {float4 positionAge;float4 velocityLife;float4 shape;float4 contact;};
struct Collider {float4 minimum;float4 maximum;};
struct Params {uint4 frame;float4 originFloor;float4 physics;uint4 emission;uint4 meshCounts;float4 meshTiming;};
#ifdef RME_VULKAN
[[vk::push_constant]] ConstantBuffer<Params> pc;
#else
ConstantBuffer<Params> pc:register(b0);
#endif
RWStructuredBuffer<Particle> particles:register(u2);
StructuredBuffer<Collider> boxes:register(t4);
uint hash(uint x){x^=x>>16;x*=0x7feb352d;x^=x>>15;x*=0x846ca68b;x^=x>>16;return x;}
float random(inout uint x){x=hash(x+0x9e3779b9);return (x>>8)*(1.0/16777216.0);}
uint births(uint tick,uint rate){return (tick/120)*rate+((tick%120)*rate)/120;}
Particle spawn(uint sequence,uint kind){uint seed=hash(sequence^pc.frame.w^(kind*0x85ebca6b));float angle=random(seed)*6.283185307;float radius=sqrt(random(seed));Particle p=(Particle)0;p.positionAge=float4(pc.originFloor.xyz,0);p.positionAge.xz+=float2(cos(angle),sin(angle))*.035*radius;
 if(kind==2){p.velocityLife=float4((random(seed)-.5)*.3,.65+random(seed)*.35,(random(seed)-.5)*.3,1.5+random(seed)*1.5);p.shape=float4(.08+random(seed)*.08,kind,random(seed),0);}
 else if(kind==1){float z=random(seed)*2-1,s=sqrt(max(0,1-z*z));p.velocityLife=float4(float3(cos(angle)*s,abs(z)*.65+.1,sin(angle)*s)*(1+random(seed)*2.5),.18+random(seed)*.35);p.shape=float4(.012+random(seed)*.012,kind,random(seed),0);}
 else {p.velocityLife=float4(cos(angle)*radius*1.65,3+random(seed)*4,sin(angle)*radius*1.65,.7+random(seed)*1.4);p.shape=float4(.007+random(seed)*.012,kind,random(seed),0);}return p;
}
#include "mesh_collision.hlsl"
Particle integrate(Particle p,uint stepIndex){const float dt=1.0/120.0;if(p.velocityLife.w<=0||p.positionAge.w>=p.velocityLife.w)return p;p.positionAge.w+=dt;if(p.positionAge.w>=p.velocityLife.w)return p;bool smoke=p.shape.y>1.5;
 p.velocityLife.xyz=(p.velocityLife.xyz+float3(0,smoke?.6:pc.physics.x,0)*dt)*exp(-(smoke?.65:pc.physics.y)*dt);
 float3 old=p.positionAge.xyz,end=old+p.velocityLife.xyz*dt,normal=0,contact=0;float radius=smoke?.005:max(.002,p.shape.x*.15),best=2;
 if(end.y<pc.originFloor.w+radius){best=saturate((old.y-pc.originFloor.w-radius)/max(old.y-end.y,1e-8));normal=float3(0,1,0);contact=lerp(old,end,best);contact.y=pc.originFloor.w+radius;}
 for(uint b=0;b<pc.emission.w;++b){float3 lo=boxes[b].minimum.xyz-radius,hi=boxes[b].maximum.xyz+radius;
  if(all(old>lo)&&all(old<hi)){float nearest=3.402823e38;uint axis=0;float sign=-1;for(uint a=0;a<3;++a){if(old[a]-lo[a]<nearest){nearest=old[a]-lo[a];axis=a;sign=-1;}if(hi[a]-old[a]<nearest){nearest=hi[a]-old[a];axis=a;sign=1;}}best=0;normal=0;normal[axis]=sign;contact=old;contact[axis]=sign<0?lo[axis]:hi[axis];break;}
  float entry=0,exit=1;float3 n=0;bool hit=true;
  for(uint a=0;a<3;++a){float d=end[a]-old[a];if(abs(d)<1e-8){if(old[a]<lo[a]||old[a]>hi[a])hit=false;continue;}float t0=(lo[a]-old[a])/d,t1=(hi[a]-old[a])/d;float sign=d>0?-1:1;if(t0>t1){float tmp=t0;t0=t1;t1=tmp;}if(t0>entry){entry=t0;n=0;n[a]=sign;}exit=min(exit,t1);if(entry>exit)hit=false;}
  if(hit&&entry>=0&&entry<=1&&entry<best&&any(n!=0)){best=entry;normal=n;contact=lerp(old,end,entry);}
 }
 SurfaceHit meshHit=(SurfaceHit)0;
 if(pc.meshCounts.x>0){float alpha0=(float)stepIndex/pc.frame.z,alpha1=(float)(stepIndex+1)/pc.frame.z;meshHit=sweepMesh(old,end,radius,alpha0,alpha1,min(best,1));}
 if(meshHit.hit&&meshHit.time<best){float3 n=meshHit.endNormal,surfaceVelocity=meshHit.displacement*(float)pc.frame.z/max(pc.meshTiming.x,1e-8);float3 relative=p.velocityLife.xyz-surfaceVelocity;float vn=dot(relative,n);p.positionAge.xyz=meshHit.endPoint+n*(radius+.0001);if(vn<0)p.velocityLife.xyz=surfaceVelocity+(relative-n*vn)*(1-pc.physics.w)-n*vn*(smoke?.05:pc.physics.z);p.shape.w+=1;p.contact.x+=1;p.contact.y+=meshHit.limited?1:0;p.contact.z=meshHit.faceId;p.contact.w=meshHit.time;return p;}
 if(best<=1){float vn=dot(p.velocityLife.xyz,normal);p.positionAge.xyz=contact+normal*.0001;if(vn<0)p.velocityLife.xyz=(p.velocityLife.xyz-normal*vn)*(1-pc.physics.w)-normal*vn*(smoke?.05:pc.physics.z);p.shape.w+=1;}else p.positionAge.xyz=end;return p;
}
[numthreads(64,1,1)]void CSMain(uint3 thread:SV_DispatchThreadID){uint id=thread.x;if(id>=pc.frame.x)return;uint halfCount=pc.frame.x/2,quarter=pc.frame.x/4;uint kind=id<halfCount?0:(id<halfCount+quarter?1:2);uint local=id-(kind==0?0:(kind==1?halfCount:halfCount+quarter)),pool=kind==0?halfCount:quarter;Particle p=particles[id];
 for(uint step=0;step<pc.frame.z;++step){uint tick=pc.frame.y+step;
  uint rate=kind==0?pc.emission.x:(pc.emission.z!=0?min(120,max(2,pc.emission.x/40)):0);uint first=births(tick,rate),last=births(tick+1,rate);uint offset=(local+pool-(first%pool))%pool;
  if(kind!=1&&offset<min(last-first,pool))p=spawn(first+offset,kind);
  if(kind==1&&pc.emission.y!=0&&tick%240==0&&local<min(pool,64))p=spawn((tick/240)*64+local,kind);
  p=integrate(p,step);
 }particles[id]=p;
}
