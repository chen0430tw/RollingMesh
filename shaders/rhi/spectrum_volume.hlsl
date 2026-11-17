#include "spectrum_medium.hlsli"
Texture2D<float4> source:register(t0);Texture2D<float> sceneDepth:register(t2);StructuredBuffer<float4> field:register(t6);SamplerState linearSampler:register(s8);
struct Output{float4 pos:SV_Position;float2 uv:TEXCOORD0;};
Output VSMain(uint id:SV_VertexID){Output o;o.uv=float2((id<<1)&2,id&2);o.pos=float4(o.uv*float2(2,-2)+float2(-1,1),0,1);return o;}
float4 at(int3 i){i=clamp(i,0,31);return field[i.x+32*(i.y+32*i.z)];}
float4 sampleField(float3 p){float3 uv=(p-medium.minimum.xyz)/(medium.maximum.xyz-medium.minimum.xyz);if(any(uv<0)||any(uv>1))return 0;float3 q=uv*32-.5;int3 i=(int3)floor(q);float3 t=frac(q);return lerp(lerp(lerp(at(i),at(i+int3(1,0,0)),t.x),lerp(at(i+int3(0,1,0)),at(i+int3(1,1,0)),t.x),t.y),lerp(lerp(at(i+int3(0,0,1)),at(i+int3(1,0,1)),t.x),lerp(at(i+int3(0,1,1)),at(i+int3(1,1,1)),t.x),t.y),t.z);}
float density(float3 p){return sampleField(p).x*medium.optics.x;}
float3 gradient(float3 p){float h=medium.config.x*.1;float3 g=float3(density(p+float3(h,0,0))-density(p-float3(h,0,0)),density(p+float3(0,h,0))-density(p-float3(0,h,0)),density(p+float3(0,0,h))-density(p-float3(0,0,h)));return g/max(length(g),1e-5);}
float2 intersectBox(float3 o,float3 d){float3 inv=1/(sign(d)*max(abs(d),1e-6)+float3(d.x==0?1e-6:0,d.y==0?1e-6:0,d.z==0?1e-6:0));float3 a=(medium.minimum.xyz-o)*inv,b=(medium.maximum.xyz-o)*inv;float3 lo=min(a,b),hi=max(a,b);return float2(max(max(lo.x,lo.y),lo.z),min(min(hi.x,hi.y),hi.z));}
float3 world(float2 uv,float z){float4 p=mul(medium.inv,float4(uv*float2(2,-2)+float2(-1,1),z,1));return p.xyz/p.w;}
float3 background(float3 p,float3 direction){float4 clip=mul(medium.vp,float4(p+direction*20,1));float2 uv=clip.xy/max(clip.w,1e-5)*float2(.5,-.5)+.5;if(clip.w<=0||any(uv<0)||any(uv>1))return lerp(float3(.25,.32,.45),float3(.65,.75,.9),saturate(direction.y*.5+.5));float rough=medium.config.w;float2 off=rough*.015;float3 c=(source.Sample(linearSampler,uv).rgb+source.Sample(linearSampler,uv+off).rgb+source.Sample(linearSampler,uv-off).rgb)/3;return pow(max(c,0),2.2);}
float dielectricFresnel(float c,float etaI,float etaT){if(abs(etaI-etaT)<1e-6)return 0;c=saturate(abs(c));float sinT2=(etaI*etaI)/(etaT*etaT)*(1-c*c);if(sinT2>=1)return 1;float ct=sqrt(1-sinT2);float rs=(etaI*c-etaT*ct)/max(etaI*c+etaT*ct,1e-6);float rp=(etaT*c-etaI*ct)/max(etaT*c+etaI*ct,1e-6);return .5*(rs*rs+rp*rp);}
float phase(float mu){float g=medium.optics.w;return (1-g*g)/(12.5663706*pow(max(1+g*g-2*g*mu,1e-4),1.5));}
float4 PSMain(Output v):SV_Target{
 float3 original=source.Sample(linearSampler,v.uv).rgb;if(medium.optics.x<=0)return float4(original,1);
 float3 origin=medium.eye.xyz,ray=normalize(world(v.uv,1)-origin);float3 originalRay=ray,entryPosition=origin,exitPosition=origin,marchOrigin=origin,lastInside=origin;float2 hit=intersectBox(origin,ray);float z=sceneDepth.Load(int3(v.pos.xy,0));float limit=z<.999999?length(world(v.uv,z)-origin):1e6;float start=max(hit.x,0),end=min(hit.y,limit);if(end<=start)return float4(original,1);
 float step=(end-start)/medium.config.z;float3 T=1,scatter=0,samplePos=origin+ray*start,refracted=ray,entryNormal=0;bool entered=false;float fresnel=0,exitWeight=1;float path=0;
 for(uint i=0;i<(uint)medium.config.z;++i){samplePos=marchOrigin+ray*(start+(i+.5)*step);float4 f=sampleField(samplePos);float d=f.x*medium.optics.x;if(d<1e-5){if(entered){exitPosition=samplePos;float3 inward=gradient(lastInside);float3 transmittedRay=refract(ray,inward,medium.optics.y);exitWeight=length(transmittedRay)>.001?1-dielectricFresnel(dot(-ray,inward),medium.optics.y,1):1;refracted=length(transmittedRay)>.001?transmittedRay:reflect(ray,inward);break;}continue;}lastInside=samplePos;exitPosition=samplePos;float strain=f.y/max(f.x,1e-6),curvature=f.z/max(f.x,1e-6);float3 sigmaA=medium.absorption.rgb*(1+medium.absorption.a*min(strain,3));float sigmaS=medium.optics.z*(1+medium.absorption.a*min(curvature,1));float3 extinction=sigmaA+sigmaS;float3 segment=exp(-extinction*d*step);
 if(!entered&&d>.01){entered=true;entryNormal=-gradient(samplePos);if(dot(entryNormal,ray)>0)entryNormal=-entryNormal;refracted=refract(ray,entryNormal,1/medium.optics.y);fresnel=dielectricFresnel(dot(-ray,entryNormal),1,medium.optics.y);entryPosition=samplePos;marchOrigin=samplePos;ray=refracted;start=-(i+.5)*step;}
 float3 incident=medium.lighting.counts.y.xxx;
 for(uint j=0;j<(uint)medium.lighting.counts.x;++j){MediumLight l=medium.lighting.lights[j];if(l.color.a<=0)continue;float3 delta=l.position.xyz-samplePos;float distance=length(delta);float3 L=l.position.w>.5?l.direction.xyz:delta/max(distance,1e-5);float2 lightHit=intersectBox(samplePos,L);float lightLength=min(max(lightHit.y,0),l.position.w>.5?1e5:distance);float optical=0;for(uint k=0;k<4;++k)optical+=density(samplePos+L*((k+.5)*lightLength/4))*lightLength/4;float atten=l.position.w>.5?1:pow(saturate(1-pow(distance/l.direction.w,4)),2)/max(distance*distance,.04);incident+=l.color.rgb*l.color.a*atten*exp(-extinction*optical)*phase(dot(L,ray));}
 scatter+=T*(1-segment)*(sigmaS/max(extinction,1e-5))*incident;T*=segment;path+=d*step;
 }
 if(!entered)return float4(original,1);
 float3 transmitted=background(exitPosition,refracted);float3 reflected=background(entryPosition,reflect(originalRay,entryNormal));float3 color=(1-fresnel)*(T*transmitted*exitWeight+scatter)+fresnel*reflected;
 return float4(pow(saturate(color),1/2.2),1);
}
