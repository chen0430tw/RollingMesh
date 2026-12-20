struct LightRecord {float4 position;float4 direction;float4 color;};
struct LightData {float4 counts;LightRecord lights[8];};
ConstantBuffer<LightData> lighting:register(b4);
float3 incidentLight(uint i,float3 p,out float3 L){LightRecord l=lighting.lights[i];float3 delta=l.position.xyz-p;float d=length(delta);L=l.position.w>.5?l.direction.xyz:delta/max(d,.0001);float falloff=l.position.w>.5?1:pow(saturate(1-pow(d/l.direction.w,4)),2)/max(d*d,.04);return l.color.rgb*l.color.a*falloff;}
#ifdef RME_SCENE_SHADOW
Texture2D<float> sunDepth:register(t5);SamplerState shadowSampler:register(s7);
cbuffer SunShadow:register(b6){float4x4 sunMatrix;float4 shadowConfig;}
float sunVisibility(float3 p){
 if(shadowConfig.w<0)return 1;float4 c=mul(sunMatrix,float4(p,1));float3 ndc=c.xyz/c.w;float2 uv=ndc.xy*float2(.5,-.5)+.5;
 // Match each PCF tap's actual texel center on the receiver plane. A constant
 // depth reference produces repeating self-shadow stripes on sloping walls.
 float3 dx=ddx(ndc),dy=ddy(ndc);float determinant=dx.x*dy.y-dx.y*dy.x;
 float2 gradient=abs(determinant)>1e-10?float2(dx.z*dy.y-dy.z*dx.y,dy.z*dx.x-dx.z*dy.x)/determinant:0;
 gradient=clamp(gradient,-8,8);
 if(any(uv<0)||any(uv>1)||ndc.z<=0||ndc.z>=1)return 1;
 float visibility=0;for(int y=-1;y<=1;++y)for(int x=-1;x<=1;++x){float2 tap=(floor(uv*shadowConfig.x+float2(x,y))+.5)/shadowConfig.x;float reference=ndc.z+dot(gradient,(tap-uv)*float2(2,-2));float d=sunDepth.SampleLevel(shadowSampler,tap,0);visibility+=reference-shadowConfig.y<=d?1:0;}
 return lerp(1,visibility/9,shadowConfig.z);
}
#endif
// Cel shading (toon): lit / shaded in two tones. counts.z / counts.w carry the 色指定 (shadow
// colour, border, highlight) packed by rs::Lighting; both 0 keeps the plain look.
// shadePack / shapePack carry the 色指定 in use: the whole project's (lighting.counts.z / w) or,
// when a material brings its own, the one packed into that draw's constants.
float3 toonLight(float3 a,float3 Li,float3 n,float3 l,float3 v,float visible,float shadePack,float shapePack){
 float ndl=dot(n,l);
 if(shadePack==0&&shapePack==0)return a*Li*visible*smoothstep(.0,.08,ndl)*.5;
 uint s=(uint)shadePack;float3 shade=float3(s&255u,(s>>8)&255u,(s>>16)&255u)/255;
 uint q=(uint)shapePack;float highlight=float(q&1023u)/1000;float border=float((q>>10)-1u)/500-1;
 float lit=smoothstep(border-.015,border+.015,ndl)*visible;
 float3 hv=l+v;float3 h=hv/max(length(hv),1e-5);float spec=smoothstep(.955,.965,dot(n,h))*highlight*lit;
 return Li*.5*(a*lerp(shade,1,lit)+spec);}
float3 toonLight(float3 a,float3 Li,float3 n,float3 l,float3 v,float visible){return toonLight(a,Li,n,l,v,visible,lighting.counts.z,lighting.counts.w);}
float3 illuminate(float3 a,float3 n,float3 v,float3 p,float metal,float rough,bool toon,float shadePack,float shapePack){float3 c=a*lighting.counts.y;float ndv=max(dot(n,v),1e-4);float alpha=max(.04,rough*rough),a2=alpha*alpha;float k=(rough+1)*(rough+1)/8;float3 F0=lerp(.04.xxx,a,metal);
 for(uint i=0;i<(uint)lighting.counts.x;++i){float3 l;float3 Li=incidentLight(i,p,l);float visible=1;
#ifdef RME_SCENE_SHADOW
 if(i==(uint)shadowConfig.w)visible=sunVisibility(p);
#endif
 if(toon){c+=toonLight(a,Li,n,l,v,visible,shadePack,shapePack);continue;}
 Li*=visible;float ndl=max(dot(n,l),0);float3 hv=l+v;float3 h=hv/max(length(hv),1e-5);float ndh=max(dot(n,h),0),vdh=max(dot(v,h),0);float den=ndh*ndh*(a2-1)+1;float D=a2/(3.14159265*den*den);float G=ndv/(ndv*(1-k)+k)*ndl/max(ndl*(1-k)+k,1e-5);float3 F=F0+(1-F0)*pow(1-vdh,5);c+=((1-F)*(1-metal)*a/3.14159265+D*G*F/max(4*ndv*ndl,1e-5))*Li*ndl;}
 return max(c,0);}
float3 illuminate(float3 a,float3 n,float3 v,float3 p,float metal,float rough,bool toon){return illuminate(a,n,v,p,metal,rough,toon,lighting.counts.z,lighting.counts.w);}
