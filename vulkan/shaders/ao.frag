#version 450
// Depth-based hemisphere obscurance: 8 directions x 4 radial samples.
// View-space radius and range falloff keep the effect local to nearby geometry.
layout(location=0) in vec2 vUV;
layout(location=0) out vec4 outAo;
layout(set=0,binding=0) uniform sampler2D positionTex;
layout(push_constant) uniform P { mat4 invProjection; vec4 params; } pc;
vec4 fetchAt(ivec2 q) {
    ivec2 size=textureSize(positionTex,0);
    return texelFetch(positionTex,clamp(q,ivec2(0),size-1),0);
}
vec3 difference(vec4 center,vec4 plus,vec4 minus) {
    vec3 a=plus.xyz-center.xyz,b=center.xyz-minus.xyz;
    if(plus.w==0.0) return b;
    if(minus.w==0.0) return a;
    return dot(a,a)<dot(b,b)?a:b;
}
void main() {
    ivec2 size=textureSize(positionTex,0),q=clamp(ivec2(vUV*size),ivec2(0),size-1);
    vec4 p=fetchAt(q);
    if(p.w==0.0) { outAo=vec4(1,0,0,1);return; }
    vec3 dx=difference(p,fetchAt(q+ivec2(1,0)),fetchAt(q-ivec2(1,0)));
    vec3 dy=difference(p,fetchAt(q+ivec2(0,1)),fetchAt(q-ivec2(0,1)));
    vec3 n=cross(dx,dy);float n2=dot(n,n);
    if(n2<1e-12) { outAo=vec4(1,p.w,0,1);return; }
    n*=inversesqrt(n2);if(dot(n,-p.xyz)<0) n=-n;
    float radius=pc.params.x;
    float radiusPixels=clamp(radius*pc.params.y/max(p.w,0.01),2.0,160.0);
    // Stable spatial rotation; no random texture or temporal noise dependency.
    float angle=fract(sin(dot(floor(gl_FragCoord.xy),vec2(12.9898,78.233)))*43758.5453)*6.2831853;
    float obscurance=0.0;
    for(int d=0;d<8;++d) {
        float a=angle+float(d)*0.78539816;vec2 direction=vec2(cos(a),sin(a));
        for(int s=1;s<=4;++s) {
            float offset=(float(s)-0.25)*radiusPixels/4.0;
            vec2 uv=vUV+direction*offset/vec2(size);
            if(any(lessThan(uv,vec2(0))) || any(greaterThanEqual(uv,vec2(1)))) continue;
            vec4 neighbor=fetchAt(ivec2(uv*size));if(neighbor.w==0.0) continue;
            vec3 delta=neighbor.xyz-p.xyz;float distance2=dot(delta,delta);
            if(distance2<1e-7 || distance2>radius*radius) continue;
            float distance=sqrt(distance2);
            float facing=max(dot(n,delta)/distance-0.08,0.0);
            float falloff=max(1.0-distance/radius,0.0);
            obscurance+=facing*falloff;
        }
    }
    float ao=clamp(1.0-obscurance*(3.0/32.0),0.20,1.0);
    outAo=vec4(ao,p.w,0,1);
}
