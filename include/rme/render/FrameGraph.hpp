#pragma once
#include "rme/rhi/RHI.hpp"
#include <vector>
#include <functional>
#include <string>
#include <cstdint>
#include <utility>
namespace rme {
class FrameGraph {
public:
    using Resource=uint32_t;
    using Pass=uint32_t;
    struct Use { Resource resource; rhi::ResourceState state; bool write; rhi::BufferState bufferState=rhi::BufferState::Undefined; };
    struct Lifetime { int first=-1,last=-1; };
    Resource importTexture(std::string name,rhi::Texture texture,bool initialized=false);
    Resource importBuffer(std::string name,rhi::Buffer buffer,bool initialized=false);
    Pass addPass(std::string name,std::vector<Use> uses,std::function<void(rhi::CommandList&)> record,bool sideEffect=false);
    void dependsOn(Pass pass,Pass prerequisite);
    void exportTexture(Resource resource,rhi::ResourceState finalState);
    void exportBuffer(Resource resource,rhi::BufferState finalState);
    bool compile(std::string& error);
    void execute(rhi::CommandList& commands)const;
    std::string dot()const;
    std::vector<std::string> passOrder()const;
    const std::vector<Lifetime>& lifetimes()const{return lifetimes_;}
    static Use read(Resource r,rhi::ResourceState s=rhi::ResourceState::ShaderRead){return {r,s,false};}
    static Use write(Resource r,rhi::ResourceState s=rhi::ResourceState::ColorWrite){return {r,s,true};}
    static Use readBuffer(Resource r,rhi::BufferState s=rhi::BufferState::ShaderRead){return {r,rhi::ResourceState::Undefined,false,s};}
    static Use writeBuffer(Resource r,rhi::BufferState s=rhi::BufferState::StorageReadWrite){return {r,rhi::ResourceState::Undefined,true,s};}
private:
    struct Imported {std::string name;rhi::Texture texture;bool initialized;rhi::Buffer buffer{};};
    struct Node {std::string name;std::vector<Use> uses;std::function<void(rhi::CommandList&)> record;bool sideEffect;};
    std::vector<Imported> resources_;
    std::vector<Node> nodes_;
    std::vector<std::pair<Pass,Pass>> explicitEdges_,edges_;
    std::vector<std::pair<Resource,rhi::ResourceState>> exports_;
    std::vector<std::pair<Resource,rhi::BufferState>> bufferExports_;
    std::vector<Pass> order_;
    std::vector<Lifetime> lifetimes_;
    bool compiled_=false;
};
}
