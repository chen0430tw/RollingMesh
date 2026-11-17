// RS v1: bounded display-space operators, after scene / MMD / particles / MME.
// RS-1 is a stable stipple illustration, NOT a particle simulation.
// RS-6 is reserved: identity style plus user color grading, NOT DPFMS.
Texture2D<float4> source:register(t0);
SamplerState linearSampler:register(s8);
struct Constants {float4 style;float4 grading;float4 dark;float4 mid;float4 light;};
#ifdef RME_VULKAN
[[vk::push_constant]] ConstantBuffer<Constants> pc;
#else
ConstantBuffer<Constants> pc:register(b0);
#endif
struct Output {float4 pos:SV_Position;float2 uv:TEXCOORD0;};
Output VSMain(uint id:SV_VertexID){Output o;o.uv=float2((id<<1)&2,id&2);o.pos=float4(o.uv*float2(2,-2)+float2(-1,1),0,1);return o;}
float luminance(float3 c){return dot(c,float3(.2126,.7152,.0722));}
float4 PSMain(Output v):SV_Target {
 float3 original=source.Sample(linearSampler,v.uv).rgb;
 if(pc.style.y<=0)return float4(original,1);
 uint width,height;source.GetDimensions(width,height);
 float2 pixel=1.0/float2(width,height);
 float3 c=original*exp2(pc.style.z);
 float y=luminance(c);c=lerp(y.xxx,c,pc.style.w);c=saturate((c-.5)*pc.grading.x+.5);
 float gx=luminance(source.Sample(linearSampler,v.uv+float2(pixel.x,0)).rgb)-luminance(source.Sample(linearSampler,v.uv-float2(pixel.x,0)).rgb);
 float gy=luminance(source.Sample(linearSampler,v.uv+float2(0,pixel.y)).rgb)-luminance(source.Sample(linearSampler,v.uv-float2(0,pixel.y)).rgb);
 float outline=saturate(length(float2(gx,gy))*5)*pc.grading.z;
 int mode=(int)pc.style.x;
 if(mode==1){float2 cell=frac(v.pos.xy/5)-.5;float dotMask=1-smoothstep(.24,.38,length(cell));c=c*(.12+.88*dotMask)+outline*c;}
 if(mode==2){float n=max(pc.grading.y-1,1);c=floor(saturate(c)*n+.5)/n;c*=1-outline;}
 if(mode==3){float l=luminance(c);c=lerp(float3(.10,.12,.16),float3(.92,.90,.84),saturate(l));c*=1-outline;}
 if(mode==5){float2 p=v.uv*2-1;c*=1-.16*saturate(dot(p,p)*.5);}
 y=saturate(luminance(c));float3 ramp=y<.5?lerp(pc.dark.rgb,pc.mid.rgb,y*2):lerp(pc.mid.rgb,pc.light.rgb,(y-.5)*2);
 c=lerp(c,ramp,pc.grading.w);
 return float4(saturate(lerp(original,c,pc.style.y)),1);
}
