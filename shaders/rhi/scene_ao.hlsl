struct Constants{float4x4 inverse;float4 settings;float4 eye;};
#ifdef RME_VULKAN
[[vk::push_constant]] ConstantBuffer<Constants> pc;
#else
ConstantBuffer<Constants> pc:register(b0);
#endif
Texture2D<float4> source:register(t0);Texture2D<float4> auxiliary:register(t1);SamplerState pointSampler:register(s8);
#ifdef AO_COMPOSITE
Texture2D<float4> sceneDepth:register(t2);
#endif
struct Output{float4 pos:SV_Position;float2 uv:TEXCOORD0;};
Output VSMain(uint id:SV_VertexID){Output o;o.uv=float2((id<<1)&2,id&2);o.pos=float4(o.uv*float2(2,-2)+float2(-1,1),0,1);return o;}
int2 depthPixel(float2 uv){return clamp(int2(floor(uv*pc.settings.xy)),int2(0,0),int2(pc.settings.xy)-1);}
float3 reconstruct(float2 uv,float depth){float2 center=(float2(depthPixel(uv))+.5)/pc.settings.xy;float4 p=mul(pc.inverse,float4(center*float2(2,-2)+float2(-1,1),depth,1));return p.xyz/p.w;}
// R contains physical occlusion; G is the user's required 8-bit code 6.
float4 encodeMask(float ao){return float4(ao,6.0/255.0,0,1);}
float4 PSMain(Output v):SV_Target{
#ifdef AO_COMPOSITE
 float3 color=source.SampleLevel(pointSampler,v.uv,0).rgb;float occlusion=auxiliary.SampleLevel(pointSampler,v.uv,0).r;color*=occlusion;
 // RollingAnime ink lines: eye.w = line width in pixels (0 = off). Silhouettes where a
 // neighbour lies much further away, creases where the depth bends sharply.
 if(pc.eye.w>0){
  float2 step=pc.eye.w/pc.settings.xy;float2 offsets[4]={float2(step.x,0),float2(-step.x,0),float2(0,step.y),float2(0,-step.y)};
  float centerDepth=sceneDepth.Load(int3(depthPixel(v.uv),0)).r;float center=centerDepth>=.999999?1e6:length(reconstruct(v.uv,centerDepth)-pc.eye.xyz);
  float d[4];float silhouette=0;
  [unroll]for(int k=0;k<4;++k){float2 uv=saturate(v.uv+offsets[k]);float z=sceneDepth.Load(int3(depthPixel(uv),0)).r;d[k]=z>=.999999?1e6:length(reconstruct(uv,z)-pc.eye.xyz);silhouette=max(silhouette,(d[k]-center)/max(center,1e-3));}
  float crease=(abs(d[0]+d[1]-2*center)+abs(d[2]+d[3]-2*center))/max(center,1e-3);
  float ink=center>=1e6?0:saturate((silhouette-.035)*30)+saturate((min(crease,1)-.02)*20);
  color=lerp(color,color*.06+float3(.012,.01,.016),saturate(ink));
 }
 return float4(color,1);
#elif defined(AO_BLUR)
 float depth=auxiliary.Load(int3(depthPixel(v.uv),0)).r;float3 p=reconstruct(v.uv,depth);float sum=0,weight=0;for(int y=-2;y<=2;++y)for(int x=-2;x<=2;++x){float2 uv=v.uv+float2(x,y)*2/pc.settings.xy;float d=auxiliary.Load(int3(depthPixel(uv),0)).r;float w=exp(-float(x*x+y*y)*.35-length(reconstruct(uv,d)-p)*20);sum+=source.SampleLevel(pointSampler,uv,0).r*w;weight+=w;}return encodeMask(sum/max(weight,1e-6));
#else
 float depth=source.Load(int3(depthPixel(v.uv),0)).r;if(depth>=.999999)return encodeMask(1);float3 p=reconstruct(v.uv,depth);float2 delta=2/pc.settings.xy;
 float2 ux=v.uv+float2(delta.x,0),uy=v.uv+float2(0,delta.y),lx=v.uv-float2(delta.x,0),ly=v.uv-float2(0,delta.y);
 float3 dx=reconstruct(ux,source.Load(int3(depthPixel(ux),0)).r)-p,dy=reconstruct(uy,source.Load(int3(depthPixel(uy),0)).r)-p;
 float3 bx=p-reconstruct(lx,source.Load(int3(depthPixel(lx),0)).r),by=p-reconstruct(ly,source.Load(int3(depthPixel(ly),0)).r);if(dot(bx,bx)<dot(dx,dx))dx=bx;if(dot(by,by)<dot(dy,dy))dy=by;
 float3 n=cross(dx,dy);float size=length(n);if(size<1e-9)return encodeMask(1);n/=size;if(dot(n,pc.eye.xyz-p)<0)n=-n;
 float radius=pc.settings.z;float pixels=clamp(radius*pc.settings.w/max(length(pc.eye.xyz-p),.05),2,80);float occ=0,weights=0;
 for(uint k=0;k<16;++k){float angle=k*2.39996323;float fraction=(k+.5)/16;float2 uv=v.uv+float2(cos(angle),sin(angle))*pixels*sqrt(fraction)/pc.settings.xy;if(any(uv<0)||any(uv>1))continue;float d=source.Load(int3(depthPixel(uv),0)).r;if(d>=.999999)continue;float3 q=reconstruct(uv,d)-p;float distance=length(q);float w=saturate(1-distance/radius);occ+=max(0,dot(n,q)/max(distance,1e-5)-.08)*w;weights+=w;}
 float ao=saturate(1-occ/max(weights,1)*2);return encodeMask(ao);
#endif
}
