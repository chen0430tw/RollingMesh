#define PSMain ColorPSMain
#include "skin.hlsl"
#undef PSMain
void PSMain(Output v){clip(albedo.Sample(linearSampler,v.uv).a*pc.color.a-pc.params.z);}
