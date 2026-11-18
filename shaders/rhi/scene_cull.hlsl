struct Candidate{float4 minimum;float4 maximum;uint4 ranges[4];float4 errors;};
StructuredBuffer<Candidate> candidates:register(t1);
RWStructuredBuffer<uint> arguments:register(u2);
RWStructuredBuffer<uint> previousLod:register(u3);
struct Constants{float4x4 vp;float4 settings;};
#ifdef RME_VULKAN
[[vk::push_constant]] ConstantBuffer<Constants> pc;
#else
ConstantBuffer<Constants> pc:register(b0);
#endif
[numthreads(64,1,1)]void CSMain(uint3 tid:SV_DispatchThreadID){uint id=tid.x;if(id>=(uint)pc.settings.x)return;Candidate draw=candidates[id];bool outside[6]={true,true,true,true,true,true};for(uint k=0;k<8;++k){float3 p=float3((k&1)?draw.maximum.x:draw.minimum.x,(k&2)?draw.maximum.y:draw.minimum.y,(k&4)?draw.maximum.z:draw.minimum.z);float4 c=mul(pc.vp,float4(p,1));outside[0]=outside[0]&&(c.x< -c.w);outside[1]=outside[1]&&(c.x>c.w);outside[2]=outside[2]&&(c.y< -c.w);outside[3]=outside[3]&&(c.y>c.w);outside[4]=outside[4]&&(c.z<0);outside[5]=outside[5]&&(c.z>c.w);}bool visible=true;for(uint j=0;j<6;++j)visible=visible&&!outside[j];
 uint levels=max(1,(uint)draw.maximum.w),old=min(previousLod[id],levels-1),lod=0;float3 center=(draw.minimum.xyz+draw.maximum.xyz)*.5;float z=max(.05,abs(mul(pc.vp,float4(center,1)).w)-length(draw.maximum.xyz-center));for(uint l=1;l<levels;++l){float tolerance=pc.settings.z*(l<=old?1.15:.85);if(draw.errors[l]*pc.settings.y/z<=tolerance)lod=l;}previousLod[id]=lod;uint4 range=draw.ranges[lod];uint offset=id*5;arguments[offset]=range.x;arguments[offset+1]=visible?1:0;arguments[offset+2]=range.y;arguments[offset+3]=range.z;arguments[offset+4]=range.w;
}
