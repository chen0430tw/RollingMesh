#pragma once
#include <cstdint>
#include <string_view>
#include <stdexcept>
namespace rme::rhi {
// Minimal state contract consumed by FrameGraph and the legacy Vulkan adapter.
// Owned resources, pipelines, drawing and submission are defined in RenderDevice.hpp.
struct Texture { uint64_t value=0; friend bool operator==(Texture,Texture)=default; explicit operator bool()const{return value!=0;} };
struct Buffer {uint64_t value=0;friend bool operator==(Buffer,Buffer)=default;explicit operator bool()const{return value!=0;}};
enum class BufferState {Undefined,Vertex,Index,UniformRead,ShaderRead,StorageReadWrite,CopySource,CopyDestination,Indirect};
inline bool isWrite(BufferState s){return s==BufferState::StorageReadWrite||s==BufferState::CopyDestination;}
inline const char* stateName(BufferState s){switch(s){case BufferState::Undefined:return "undefined";case BufferState::Vertex:return "vertex";case BufferState::Index:return "index";case BufferState::UniformRead:return "uniform-read";case BufferState::ShaderRead:return "shader-read";case BufferState::StorageReadWrite:return "storage-read-write";case BufferState::CopySource:return "copy-source";case BufferState::CopyDestination:return "copy-destination";case BufferState::Indirect:return "indirect";}return "invalid";}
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
    virtual void transition(Buffer,BufferState){throw std::logic_error("buffer transitions unsupported by this adapter");}
    virtual void beginPass(std::string_view name)=0;
    virtual void endPass()=0;
};
}
