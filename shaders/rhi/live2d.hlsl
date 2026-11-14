// Independent RHI implementation of Cubism drawable color and mask semantics.
struct Constants {float4 transform;float4 multiply;float4 screen;float4 material;float4 clipTransform;};
#ifdef RME_VULKAN
[[vk::push_constant]] ConstantBuffer<Constants> pc;
#else
ConstantBuffer<Constants> pc:register(b0);
#endif
Texture2D<float4> atlas:register(t0);
Texture2D<float4> clipMask:register(t1);
SamplerState linearSampler:register(s8);
struct Input {float2 position:POSITION;float2 uv:TEXCOORD0;};
struct Output {float4 position:SV_Position;float2 uv:TEXCOORD0;float2 maskUV:TEXCOORD1;};
Output VSMain(Input v){Output o;float2 p=v.position*pc.transform.xy+pc.transform.zw;o.position=float4(p,0,1);o.uv=float2(v.uv.x,1-v.uv.y);float2 maskPosition=v.position*pc.clipTransform.xy+pc.clipTransform.zw;o.maskUV=float2(maskPosition.x*.5+.5,.5-maskPosition.y*.5);return o;}
float4 PSMain(Output v):SV_Target {
 float4 t=atlas.Sample(linearSampler,v.uv);
 // A white mask buffer accumulates product(1-sourceAlpha); model shading reads its complement.
 if(pc.material.w>.5)return t.aaaa;
 t.rgb*=pc.multiply.rgb;t.rgb=t.rgb+pc.screen.rgb-t.rgb*pc.screen.rgb;
 t.a*=pc.material.x;t.rgb*=t.a;
 if(pc.material.y>.5){float m=clipMask.Sample(linearSampler,v.maskUV).r;float coverage=pc.material.z>.5?m:1-m;t*=coverage;}
 return t;
}
