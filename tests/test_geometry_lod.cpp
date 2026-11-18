#include "rme/geometry/GeometryLod.hpp"
#include <cmath>
#include <cstdio>
#include <set>
int main(){
    using namespace rme;int errors=0;auto check=[&](bool b,const char*n){std::printf("%s %s\n",b?"PASS":"FAIL",n);errors+=!b;};
    std::vector<Vertex> vertices;std::vector<uint32_t> indices;constexpr unsigned n=64;
    for(unsigned y=0;y<=n;++y)for(unsigned x=0;x<=n;++x){Vertex v;v.position={float(x)/n,0,float(y)/n};v.normal={0,1,0};v.uv={float(x)/n,float(y)/n};vertices.push_back(v);}
    for(unsigned y=0;y<n;++y)for(unsigned x=0;x<n;++x){uint32_t a=y*(n+1)+x,b=a+1,c=a+n+1,d=c+1;indices.insert(indices.end(),{a,c,b,b,c,d});}
    auto lod=simplifyGeometry(vertices,indices,16);check(lod.indices.size()<indices.size()*.8&&lod.error>0,"dense mesh produces actual simplified geometry with measured error");
    std::set<uint32_t> used(lod.indices.begin(),lod.indices.end());bool boundary=true;for(unsigned x=0;x<=n;++x)boundary=boundary&&used.contains(x)&&used.contains(n*(n+1)+x);check(boundary,"open mesh boundary is retained");
    bool winding=true;for(size_t i=0;i<lod.indices.size();i+=3){auto a=vertices[lod.indices[i]].position,b=vertices[lod.indices[i+1]].position,c=vertices[lod.indices[i+2]].position;winding=winding&&cross(b-a,c-a).y>0;}check(winding,"surviving triangles retain winding");
    auto repeated=simplifyGeometry(vertices,indices,16);check(repeated.indices==lod.indices&&repeated.error==lod.error,"LOD generation is deterministic");
    std::vector<uint32_t> classes(vertices.size());for(uint32_t i=0;i<classes.size();++i)classes[i]=i;auto skinned=simplifyGeometry(vertices,indices,16,1,classes);check(skinned.indices==indices&&skinned.error==0,"different skin influence classes cannot collapse together");
    std::printf("original=%zu simplified=%zu error=%g\n",indices.size()/3,lod.indices.size()/3,lod.error);return errors?1:0;
}
