#version 450
// Separable bilateral filter. G carries linear depth, preventing foreground /
// background silhouettes from bleeding into each other.
layout(location=0) in vec2 vUV;
layout(location=0) out vec4 outAo;
layout(set=0,binding=0) uniform sampler2D aoTex;
layout(push_constant) uniform P { mat4 invProjection; vec4 params; } pc;
void main() {
    ivec2 size=textureSize(aoTex,0),q=clamp(ivec2(vUV*size),ivec2(0),size-1);
    vec2 center=texelFetch(aoTex,q,0).rg;
    if(center.y==0.0) { outAo=vec4(1,0,0,1);return; }
    ivec2 axis=ivec2(pc.params.zw);
    float total=0.0,weights=0.0;
    for(int i=-3;i<=3;++i) {
        vec2 sampleAo=texelFetch(aoTex,clamp(q+axis*i,ivec2(0),size-1),0).rg;
        if(sampleAo.y==0.0) continue;
        float dz=abs(sampleAo.y-center.y);
        float weight=exp(-float(i*i)/5.0-dz/max(0.03,center.y*0.015));
        total+=sampleAo.x*weight;weights+=weight;
    }
    outAo=vec4(total/max(weights,1e-6),center.y,0,1);
}
