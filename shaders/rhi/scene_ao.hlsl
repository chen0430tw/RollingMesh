// ink: line colour rgb, colour trace; stroke: taper, reference distance, inner lines, layer mode
// (0 picture, 1 colour layer, 2 line layer); photo: glow, diffusion, gradient, glow threshold;
// para: gradient colour rgb, angle (radians, 0 = from the top).
struct Constants{float4x4 inverse;float4 settings;float4 eye;float4 ink;float4 stroke;float4 photo;float4 para;};
#ifdef RME_VULKAN
[[vk::push_constant]] ConstantBuffer<Constants> pc;
#else
ConstantBuffer<Constants> pc:register(b0);
#endif
Texture2D<float4> source:register(t0);Texture2D<float4> auxiliary:register(t1);SamplerState pointSampler:register(s8);
#ifdef AO_COMPOSITE
Texture2D<float4> sceneDepth:register(t2);
// 赛璐璐吃撮影: how much painted cel lies over each pixel. A finished drawing brings its own
// lines and its own shading, so neither the AO nor the ink lines touch it — and the 3D it
// hides must not have its edges stroked onto the painting. Transparent where there is no
// drawing, or when the cels go over the finished frame instead.
Texture2D<float4> celCoverage:register(t4);
// RollingAnime: line colours of the materials that bring their own (色指定表). rgb is the
// colour, a > .5 marks a slot in use; the scene writes its slot into the picture's alpha.
cbuffer InkPalette:register(b3){float4 inkSlots[8];}
#endif
struct Output{float4 pos:SV_Position;float2 uv:TEXCOORD0;};
Output VSMain(uint id:SV_VertexID){Output o;o.uv=float2((id<<1)&2,id&2);o.pos=float4(o.uv*float2(2,-2)+float2(-1,1),0,1);return o;}
int2 depthPixel(float2 uv){return clamp(int2(floor(uv*pc.settings.xy)),int2(0,0),int2(pc.settings.xy)-1);}
float3 reconstruct(float2 uv,float depth){float2 center=(float2(depthPixel(uv))+.5)/pc.settings.xy;float4 p=mul(pc.inverse,float4(center*float2(2,-2)+float2(-1,1),depth,1));return p.xyz/p.w;}
// R contains physical occlusion; G is the user's required 8-bit code 6.
float4 encodeMask(float ao){return float4(ao,6.0/255.0,0,1);}
float4 PSMain(Output v):SV_Target{
#ifdef AO_COMPOSITE
 float3 color=source.SampleLevel(pointSampler,v.uv,0).rgb;float occlusion=auxiliary.SampleLevel(pointSampler,v.uv,0).r;
 // Paint covers a pixel when it, or a neighbour, is painted: the drawing's anti-aliased rim
 // would otherwise sit next to the depth the opaque part wrote and read as a one-pixel cliff.
 float painted=0;
 {float2 step=1.5/pc.settings.xy;
  [unroll]for(int sy=-1;sy<=1;++sy)[unroll]for(int sx=-1;sx<=1;++sx)
   painted=max(painted,celCoverage.SampleLevel(pointSampler,saturate(v.uv+float2(sx,sy)*step),0).a);}
 color*=lerp(occlusion,1,painted);
 float centerDepth=sceneDepth.Load(int3(depthPixel(v.uv),0)).r;bool sky=centerDepth>=.999999;
 // RollingAnime ink lines: eye.w = line width in pixels (0 = off). Silhouettes where a
 // neighbour lies much further away, creases where the depth bends sharply. 線の強弱: nearer
 // surfaces get wider lines (taper) and big depth steps (outer contours) a second, wider ring.
 float ink=0;float3 ownInk=pc.ink.rgb;
 {uint slot=(uint)round((1-source.SampleLevel(pointSampler,v.uv,0).a)*255);
  if(slot>=1&&slot<=8&&inkSlots[slot-1].a>.5)ownInk=inkSlots[slot-1].rgb;}
 float3 lineColor=lerp(ownInk,color*.25,pc.ink.w);
 if(pc.eye.w>0&&!sky){
  float center=length(reconstruct(v.uv,centerDepth)-pc.eye.xyz);
  float closeness=lerp(1,clamp(pc.stroke.y/max(center,1e-3),.4,1.8),pc.stroke.x);
  float2 step=max(1,pc.eye.w*closeness)/pc.settings.xy;float2 offsets[4]={float2(step.x,0),float2(-step.x,0),float2(0,step.y),float2(0,-step.y)};
  float d[4];float silhouette=0,outer=0;
  [unroll]for(int k=0;k<4;++k){float2 uv=saturate(v.uv+offsets[k]);float z=sceneDepth.Load(int3(depthPixel(uv),0)).r;d[k]=z>=.999999?1e6:length(reconstruct(uv,z)-pc.eye.xyz);silhouette=max(silhouette,(d[k]-center)/max(center,1e-3));
   float2 wide=saturate(v.uv+offsets[k]*2);float z2=sceneDepth.Load(int3(depthPixel(wide),0)).r;float d2=z2>=.999999?1e6:length(reconstruct(wide,z2)-pc.eye.xyz);outer=max(outer,(d2-center)/max(center,1e-3));}
  float crease=(abs(d[0]+d[1]-2*center)+abs(d[2]+d[3]-2*center))/max(center,1e-3);
  ink=saturate(max(saturate((silhouette-.035)*30),saturate((outer-.3)*5))+saturate((min(crease,1)-.02)*20)*pc.stroke.z)*(1-painted);
 }
 if(pc.stroke.w>1.5)return float4(lineColor,ink);          // line layer (straight alpha)
 if(pc.stroke.w>.5)return float4(color,sky?0:1);           // colour layer: no lines, no 撮影
 color=lerp(color,lineColor,ink);
 // 撮影: 透過光 (glow of bright parts) and ディフュージョン (soft overall diffusion) from a
 // golden-angle disc around the pixel, then パラ (a gradient wash over the frame).
 if(pc.photo.x>0||pc.photo.y>0){
  float radius=max(3,18*pc.settings.y/1080);float3 blur=0,glow=0;
  [loop]for(int k=0;k<32;++k){float a=k*2.39996323;float r=sqrt((k+.5)/32)*radius;float2 uv=saturate(v.uv+float2(cos(a),sin(a))*r/pc.settings.xy);
   float3 s=source.SampleLevel(pointSampler,uv,0).rgb;blur+=s;float l=dot(s,float3(.2126,.7152,.0722));glow+=s*saturate((l-pc.photo.w)/max(pc.photo.w,.05));}
  blur/=32;glow/=32;
  color=lerp(color,max(color,blur)*1.08,pc.photo.y)+glow*pc.photo.x;
 }
 if(pc.photo.z>0){float2 toward=float2(sin(pc.para.w),-cos(pc.para.w));float t=saturate(dot(v.uv-.5,toward)+.5);
  color=lerp(color,color*pc.para.rgb*1.35+pc.para.rgb*.06,t*pc.photo.z);}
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
