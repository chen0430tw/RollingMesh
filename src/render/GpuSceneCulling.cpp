#include "rme/render/GpuSceneCulling.hpp"
#include "rme/rhi/UploadRing.hpp"
#include <fstream>
#include <filesystem>
#include <cstring>
namespace rme {
using namespace rhi;
struct GpuSceneCulling::Impl {
    RenderDevice&d;Pipeline pipeline{};Buffer source{},args{},lods{};BindingGroup group{};
    std::vector<GpuDrawCandidate> previous;uint32_t count=0;
    Impl(RenderDevice&device):d(device){}
    ~Impl(){if(group)d.destroy(group);if(source)d.destroy(source);if(args)d.destroy(args);if(lods)d.destroy(lods);if(pipeline)d.destroy(pipeline);}
};
GpuSceneCulling::GpuSceneCulling(RenderDevice&d,const std::string&dir):impl_(std::make_unique<Impl>(d)){
    PipelineDesc p;std::ifstream f(std::filesystem::u8path(dir+"/scene_cull.cs"+(d.backend()==Backend::Vulkan?".vk":".dx")),std::ios::binary);if(!f)throw std::runtime_error("missing scene culling shader");p.compute={std::istreambuf_iterator<char>(f),{}};p.constants=80;p.bindings={{1,BindingType::StorageBufferRead},{2,BindingType::StorageBufferWrite},{3,BindingType::StorageBufferWrite}};p.name="scene visibility and LOD";impl_->pipeline=d.createPipeline(p);
}
GpuSceneCulling::~GpuSceneCulling()=default;
void GpuSceneCulling::shutdown(){impl_.reset();}
void GpuSceneCulling::prepare(std::span<const GpuDrawCandidate> input){
    auto&i=*impl_;i.count=uint32_t(input.size());
    if(input.size()==i.previous.size()&&(input.empty()||std::memcmp(input.data(),i.previous.data(),input.size_bytes())==0))return;
    auto&d=i.d;if(i.group)d.destroy(i.group);if(i.source)d.destroy(i.source);if(i.args)d.destroy(i.args);if(i.lods)d.destroy(i.lods);i.group={};i.source={};i.args={};i.lods={};i.previous.assign(input.begin(),input.end());if(input.empty())return;
    i.source=d.createBuffer({input.size_bytes(),BufferUsage::Storage,Memory::DeviceLocal,"draw bounds and LODs"},{reinterpret_cast<const std::byte*>(input.data()),input.size_bytes()});
    i.args=d.createBuffer({input.size()*sizeof(DrawIndexedArguments),BufferUsage::Storage|BufferUsage::Indirect|BufferUsage::CopySource,Memory::DeviceLocal,"culled draw arguments"});
    std::vector<uint32_t> zeros(input.size());i.lods=d.createBuffer({zeros.size()*4,BufferUsage::Storage,Memory::DeviceLocal,"LOD hysteresis"},bytes(zeros));
    Binding b[]{{1,{},i.source,0,input.size_bytes(),sizeof(GpuDrawCandidate)},{2,{},i.args,0,input.size()*20,4},{3,{},i.lods,0,input.size()*4,4}};i.group=d.createBindings(i.pipeline,b);
}
FrameGraph::Resource GpuSceneCulling::addPass(FrameGraph&graph,const float*vp,float pixels,float error){
    auto&i=*impl_;if(!i.count)throw std::logic_error("empty GPU draw list");
    auto source=graph.importBuffer("scene draw candidates",i.source,true),args=graph.importBuffer("visible draw arguments",i.args),lods=graph.importBuffer("previous LOD",i.lods,true);
    struct Constants{float vp[16];float settings[4];};Constants pc{};std::copy_n(vp,16,pc.vp);pc.settings[0]=float(i.count);pc.settings[1]=pixels;pc.settings[2]=error;
    graph.addPass("scene GPU frustum and LOD",{FrameGraph::readBuffer(source),FrameGraph::writeBuffer(args),FrameGraph::writeBuffer(lods)},[this,pc](CommandList&base){auto&c=static_cast<GraphicsCommandList&>(base);c.setPipeline(impl_->pipeline);c.setBindings(impl_->group);c.setConstants(bytes(pc));c.dispatch((impl_->count+63)/64);});return args;
}
void GpuSceneCulling::submitted(uint64_t){}
Buffer GpuSceneCulling::arguments()const{return impl_->args;}
std::vector<DrawIndexedArguments> GpuSceneCulling::readArguments()const{auto&i=*impl_;if(!i.count)return {};auto bytes=i.d.readBuffer(i.args,i.count*20);std::vector<DrawIndexedArguments> args(i.count);std::memcpy(args.data(),bytes.data(),bytes.size());return args;}
}
