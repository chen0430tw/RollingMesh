struct LightRecord {float4 position;float4 direction;float4 color;};
struct LightData {float4 counts;LightRecord lights[8];};
ConstantBuffer<LightData> lighting:register(b4);
float3 incidentLight(uint i,float3 p,out float3 L){LightRecord l=lighting.lights[i];float3 delta=l.position.xyz-p;float d=length(delta);L=l.position.w>.5?l.direction.xyz:delta/max(d,.0001);float falloff=l.position.w>.5?1:pow(saturate(1-pow(d/l.direction.w,4)),2)/max(d*d,.04);return l.color.rgb*l.color.a*falloff;}
float3 illuminate(float3 a,float3 n,float3 v,float3 p,float metal,float rough,bool toon){float3 c=a*lighting.counts.y;float ndv=max(dot(n,v),1e-4);float alpha=max(.04,rough*rough),a2=alpha*alpha;float k=(rough+1)*(rough+1)/8;float3 F0=lerp(.04.xxx,a,metal);
 for(uint i=0;i<(uint)lighting.counts.x;++i){float3 l;float3 Li=incidentLight(i,p,l);float ndl=max(dot(n,l),0);if(toon){c+=a*Li*smoothstep(.0,.08,ndl)*.5;continue;}float3 hv=l+v;float3 h=hv/max(length(hv),1e-5);float ndh=max(dot(n,h),0),vdh=max(dot(v,h),0);float den=ndh*ndh*(a2-1)+1;float D=a2/(3.14159265*den*den);float G=ndv/(ndv*(1-k)+k)*ndl/max(ndl*(1-k)+k,1e-5);float3 F=F0+(1-F0)*pow(1-vdh,5);c+=((1-F)*(1-metal)*a/3.14159265+D*G*F/max(4*ndv*ndl,1e-5))*Li*ndl;}
 return max(c,0);}
