#define PSMain ColorPSMain
#include "mmd.hlsl"
#undef PSMain
void PSMain(Output v){clip(atlas.Sample(linearSampler,v.uv).a*pc.diffuse.a-.003);}
