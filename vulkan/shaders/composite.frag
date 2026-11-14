#version 450

// Composite: HDR scene + bloom -> Reinhard tonemap -> gamma -> swapchain (LDR).
layout(location = 0) in  vec2 vUV;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D sceneTex;
layout(set = 0, binding = 1) uniform sampler2D bloomTex;
layout(set=0,binding=2) uniform sampler2D aoTex;
layout(set=0,binding=3) uniform sampler2D positionTex;
layout(push_constant) uniform P { vec4 params; } pc;   // x = bloom strength

float upsampleAo(float depth) {
    if(depth==0.0)return 1.0;
    ivec2 size=textureSize(aoTex,0);vec2 p=vUV*vec2(size)-0.5;
    ivec2 base=ivec2(floor(p));vec2 f=fract(p);
    float sum=0.0,weights=0.0;
    for(int y=0;y<2;++y)for(int x=0;x<2;++x) {
        vec2 value=texelFetch(aoTex,clamp(base+ivec2(x,y),ivec2(0),size-1),0).rg;
        if(value.y==0.0)continue;
        vec2 w=mix(vec2(1)-f,f,vec2(x,y));
        float weight=w.x*w.y*exp(-abs(depth-value.y)/max(0.03,depth*0.015));
        sum+=value.x*weight;weights+=weight;
    }
    return weights>1e-6?sum/weights:1.0;
}
void main() {
    vec3 hdr   = texture(sceneTex, vUV).rgb;
    vec3 bloom = texture(bloomTex, vUV).rgb;
    vec4 position=texture(positionTex,vUV);
    float ao=pc.params.y>0.0 || pc.params.z>0.5 ? upsampleAo(position.w):1.0;
    if(pc.params.z>0.5) {
        if(pc.params.z<1.5)outColor=vec4(vec3(ao),1);
        else if(pc.params.z<2.5) {
            vec3 n=normalize(cross(dFdx(position.xyz),dFdy(position.xyz)));
            if(dot(n,-position.xyz)<0)n=-n;
            outColor=position.w>0.0?vec4(n*.5+.5,1):vec4(0,0,0,1);
        } else outColor=vec4(vec3(clamp(position.w/20.0,0.0,1.0)),1);
        return;
    }
    // Forward-renderer approximation: apply bounded contact darkening to scene
    // radiance; bloom and overlays remain independent. Not ambient-only lighting.
    vec3 c = hdr * mix(1.0,ao,pc.params.y) + bloom * pc.params.x;
    c = c / (c + vec3(1.0));            // Reinhard tonemap
    c = pow(c, vec3(1.0 / 2.2));        // gamma
    outColor = vec4(c, 1.0);
}
