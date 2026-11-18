#include "rme/geometry/GeometryLod.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>
#include <stdexcept>
namespace rme {
GeometryLod simplifyGeometry(std::span<const Vertex>vertices,std::span<const uint32_t>indices,unsigned cells,float maxUvDeviation,std::span<const uint32_t>classes){
    if(!cells||indices.size()%3||!std::isfinite(maxUvDeviation)||maxUvDeviation<0||(!classes.empty()&&classes.size()!=vertices.size()))throw std::invalid_argument("invalid LOD input");
    GeometryLod result;if(indices.empty())return result;
    Vec3 lo{INFINITY,INFINITY,INFINITY},hi{-INFINITY,-INFINITY,-INFINITY};
    std::map<std::pair<uint32_t,uint32_t>,unsigned> edges;std::set<uint32_t> used,locked;
    for(auto i:indices){if(i>=vertices.size())throw std::invalid_argument("LOD index outside vertex buffer");auto p=vertices[i].position;if(!std::isfinite(p.x)||!std::isfinite(p.y)||!std::isfinite(p.z))throw std::invalid_argument("invalid LOD position");used.insert(i);lo={std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};hi={std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};}
    for(size_t i=0;i<indices.size();i+=3)for(int e=0;e<3;++e){auto a=indices[i+e],b=indices[i+(e+1)%3];if(a>b)std::swap(a,b);++edges[{a,b}];}
    for(auto&[edge,count]:edges)if(count!=2){locked.insert(edge.first);locked.insert(edge.second);}
    float cell=std::max({hi.x-lo.x,hi.y-lo.y,hi.z-lo.z,1e-6f})/cells;
    std::map<std::array<int,3>,std::vector<uint32_t>> buckets;std::vector<uint32_t> remap(vertices.size());
    for(auto i:used){remap[i]=i;if(locked.contains(i))continue;auto&v=vertices[i];auto p=v.position-lo;std::array<int,3>key{int(std::floor(p.x/cell)),int(std::floor(p.y/cell)),int(std::floor(p.z/cell))};auto&bucket=buckets[key];
        bool found=false;for(auto j:bucket){auto&w=vertices[j];if((!classes.empty()&&classes[i]!=classes[j])||dot(v.normal,w.normal)<.95f||std::abs(v.uv.x-w.uv.x)>maxUvDeviation||std::abs(v.uv.y-w.uv.y)>maxUvDeviation)continue;remap[i]=j;found=true;break;}if(!found)bucket.push_back(i);
    }
    // Reject remaps that flip any surviving face; retry until all are safe.
    bool changed;do{changed=false;for(size_t i=0;i<indices.size();i+=3){auto a=indices[i],b=indices[i+1],c=indices[i+2];auto x=remap[a],y=remap[b],z=remap[c];if(x==y||y==z||x==z)continue;auto original=cross(vertices[b].position-vertices[a].position,vertices[c].position-vertices[a].position);auto reduced=cross(vertices[y].position-vertices[x].position,vertices[z].position-vertices[x].position);if(dot(original,reduced)<=0){for(auto j:{a,b,c})if(remap[j]!=j){remap[j]=j;changed=true;}}}}while(changed);
    std::set<std::array<uint32_t,3>> faces;
    for(size_t i=0;i<indices.size();i+=3){auto a=remap[indices[i]],b=remap[indices[i+1]],c=remap[indices[i+2]];if(a==b||b==c||a==c)continue;std::array<uint32_t,3>key{a,b,c};std::sort(key.begin(),key.end());if(faces.insert(key).second)result.indices.insert(result.indices.end(),{a,b,c});}
    if(result.indices.empty()){result.indices.assign(indices.begin(),indices.end());return result;}
    for(auto i:used)result.error=std::max(result.error,length(vertices[i].position-vertices[remap[i]].position));
    return result;
}
}
