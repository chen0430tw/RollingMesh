#include "spectrum_medium.hlsli"
RWStructuredBuffer<float4> field:register(u6);
[numthreads(4,4,4)]void CSMain(uint3 id:SV_DispatchThreadID){if(any(id>=32))return;float3 p=lerp(medium.minimum.xyz,medium.maximum.xyz,(id+.5)/32.0);float h=medium.config.x;float4 sum=0;
for(uint i=0;i<64;++i){FieldParticle particle=medium.particles[i];float3 q=p-particle.position.xyz;float r=dot(q,q)/(h*h);if(r<1){float mass=particle.position.w*315/(64*3.14159265*h*h*h)*pow(1-r,3);sum+=mass*float4(1,particle.shape.xyz);}}
field[id.x+32*(id.y+32*id.z)]=sum;}
