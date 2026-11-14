struct Params {uint4 values;};
ConstantBuffer<Params> params:register(b1);
RWStructuredBuffer<uint> result:register(u2);
StructuredBuffer<uint> source:register(t3);
[numthreads(64,1,1)]void CSMain(uint3 id:SV_DispatchThreadID){result[id.x]=id.x*17+11+params.values.x+source[id.x];}
