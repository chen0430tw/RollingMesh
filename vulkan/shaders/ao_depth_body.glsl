// Decode D3D [0,1] depth after undoing the renderer's Vulkan Y flip.
layout(location=0) in vec2 vUV;
layout(location=0) out vec4 outData;
#ifdef RME_DEPTH_MS
layout(set=0,binding=0) uniform sampler2DMS depthTex;
#else
layout(set=0,binding=0) uniform sampler2D depthTex;
#endif
layout(push_constant) uniform P { mat4 invProjection; vec4 params; } pc;
void main() {
#ifdef RME_DEPTH_MS
    ivec2 pixel=clamp(ivec2(vUV*textureSize(depthTex)),ivec2(0),textureSize(depthTex)-1);
    float depth=1.0;
    for(int i=0;i<textureSamples(depthTex);++i) depth=min(depth,texelFetch(depthTex,pixel,i).r);
#else
    ivec2 size=textureSize(depthTex,0);
    ivec2 pixel=clamp(ivec2(vUV*size),ivec2(0),size-1);
    float depth=texelFetch(depthTex,pixel,0).r;
#endif
    if(depth>=0.9999999) { outData=vec4(0);return; }
    vec2 ndc=vUV*2.0-1.0;ndc.y=-ndc.y;
    vec4 pos=pc.invProjection*vec4(ndc,depth,1);
    vec3 p=pos.xyz/pos.w;
    outData=vec4(p,max(-p.z,0.0));
}
