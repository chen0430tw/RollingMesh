#pragma once
#include <cstdint>
#include <string_view>
namespace rme::rhi {
// Minimal state contract consumed by FrameGraph and the legacy Vulkan adapter.
// Owned resources, pipelines, drawing and submission are defined in RenderDevice.hpp.
struct Texture { uint64_t value=0; friend bool operator==(Texture,Texture)=default; explicit operator bool()const{return value!=0;} };
enum class ResourceState { Undefined,ShaderRead,DepthRead,ColorWrite,DepthWrite,CopySource,CopyDestination,Present,StorageReadWrite };
inline bool isWrite(ResourceState s){return s==ResourceState::ColorWrite||s==ResourceState::DepthWrite||s==ResourceState::CopyDestination||s==ResourceState::StorageReadWrite;}
inline const char* stateName(ResourceState s) {
    switch(s){case ResourceState::Undefined:return "undefined";case ResourceState::ShaderRead:return "shader-read";
    case ResourceState::DepthRead:return "depth-read";case ResourceState::ColorWrite:return "color-write";
    case ResourceState::DepthWrite:return "depth-write";case ResourceState::CopySource:return "copy-source";
    case ResourceState::CopyDestination:return "copy-destination";case ResourceState::Present:return "present";
    case ResourceState::StorageReadWrite:return "storage-read-write";}return "invalid";
}
class CommandList {
public:
    virtual ~CommandList()=default;
    virtual void transition(Texture texture,ResourceState state)=0;
    virtual void beginPass(std::string_view name)=0;
    virtual void endPass()=0;
};
}
