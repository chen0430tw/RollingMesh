#include "rme/render/ScenePostProcess.hpp"
#include <fstream>
#include <filesystem>
#include <cmath>
#include <algorithm>
namespace rme {
using namespace rhi;
struct ScenePostProcess::Impl {
    RenderDevice&d;Pipeline ao{},blur{},composite{};Texture raw{},filtered{},color{};BindingGroup aoGroup{},blurGroup{},compositeGroup{};uint32_t width=0,height=0;float outline=0;Look look;int layer=0;
    Buffer ink{};std::array<std::array<float,4>,ScenePostProcess::inkSlots> inkColors{};
    // The composite's inputs, kept so the cel coverage can be swapped without a resize.
    Texture sceneHdr{},sceneDepth{},blank{},coverage{};
    Impl(RenderDevice&dev):d(dev){}
    void bindComposite(){if(compositeGroup)d.destroy(compositeGroup);
        Binding c[]{{0,sceneHdr},{1,filtered},{2,sceneDepth},{3,{},ink,0,sizeof(inkColors)},{4,coverage?coverage:blank}};
        compositeGroup=d.createBindings(composite,c);}
    void release(){for(auto g:{aoGroup,blurGroup,compositeGroup})if(g)d.destroy(g);for(auto t:{raw,filtered,color})if(t)d.destroy(t);aoGroup={};blurGroup={};compositeGroup={};raw={};filtered={};color={};}
    ~Impl(){release();if(ink)d.destroy(ink);if(blank)d.destroy(blank);for(auto p:{ao,blur,composite})if(p)d.destroy(p);}
};
ScenePostProcess::ScenePostProcess(RenderDevice&d,const std::string&dir):impl_(std::make_unique<Impl>(d)){
    auto shader=[&](const char*name,const char*stage){std::ifstream f(std::filesystem::u8path(dir+"/"+name+"."+stage+(d.backend()==Backend::Vulkan?".vk":".dx")),std::ios::binary);if(!f)throw std::runtime_error("missing AO shader");return std::vector<uint8_t>{std::istreambuf_iterator<char>(f),{}};};
    auto make=[&](const char*name,Format format,bool depth=false){PipelineDesc p;p.vertex=shader(name,"vs");p.pixel=shader(name,"ps");p.colors={format};p.depthWrite=p.depthTest=false;p.constants=160;p.bindings={{0,BindingType::Texture},{1,BindingType::Texture}};if(depth){p.bindings.push_back({2,BindingType::Texture});p.bindings.push_back({3,BindingType::UniformBuffer});p.bindings.push_back({4,BindingType::Texture});}p.bindings.push_back({8,BindingType::Sampler,{Filter::Nearest,Address::Clamp}});p.name=name;return d.createPipeline(p);};
    impl_->ao=make("scene_ao",Format::RGBA8);impl_->blur=make("scene_ao_blur",Format::RGBA8);impl_->composite=make("scene_ao_composite",Format::RGBA16Float,true);
    impl_->ink=d.createBuffer({sizeof(impl_->inkColors),BufferUsage::Uniform,Memory::DeviceLocal,"anime ink palette"},bytes(impl_->inkColors));
    const std::array<uint8_t,4> clear{0,0,0,0};
    impl_->blank=d.createTexture({1,1,1,1,Format::RGBA8,TextureUsage::Sampled,"no cel coverage"},bytes(clear));
}
ScenePostProcess::~ScenePostProcess()=default;
void ScenePostProcess::resize(uint32_t w,uint32_t h,Texture hdr,Texture depth){auto&i=*impl_;i.release();i.width=w;i.height=h;
    i.raw=i.d.createTexture({(w+1)/2,(h+1)/2,1,1,Format::RGBA8,TextureUsage::Color|TextureUsage::Sampled,"half resolution AO"});i.filtered=i.d.createTexture({(w+1)/2,(h+1)/2,1,1,Format::RGBA8,TextureUsage::Color|TextureUsage::Sampled|TextureUsage::CopySource,"bilateral AO mask"});i.color=i.d.createTexture({w,h,1,1,Format::RGBA16Float,TextureUsage::Color|TextureUsage::Sampled,"HDR with AO"});
    Binding a[]{{0,depth},{1,depth}};i.aoGroup=i.d.createBindings(i.ao,a);Binding b[]{{0,i.raw},{1,depth}};i.blurGroup=i.d.createBindings(i.blur,b);i.sceneHdr=hdr;i.sceneDepth=depth;i.bindComposite();
}
FrameGraph::Resource ScenePostProcess::addAo(FrameGraph&graph,FrameGraph::Resource hdr,FrameGraph::Resource depth,const Camera&camera){auto&i=*impl_;
    struct Constants{float inverse[16];float settings[4];float eye[4];std::array<float,4> ink,line,photo,para;};Constants pc{};
    pc.ink=i.look.ink;pc.line=i.look.line;pc.line[3]=float(i.layer);pc.photo=i.look.photo;pc.para=i.look.para;camera.inverseViewProj(pc.inverse);pc.settings[0]=float(i.width);pc.settings[1]=float(i.height);pc.settings[2]=.55f;pc.settings[3]=float(i.height)/(2*std::tan(camera.fovY()*.5f));pc.eye[0]=camera.eye().x;pc.eye[1]=camera.eye().y;pc.eye[2]=camera.eye().z;pc.eye[3]=i.outline>0?std::max(1.f,i.outline*float(i.height)/1080.f):0.f;
    auto raw=graph.importTexture("raw SSAO",i.raw),filtered=graph.importTexture("filtered SSAO",i.filtered),out=graph.importTexture("AO scene HDR",i.color);
    auto draw=[pc](CommandList&base,Texture target,Pipeline p,BindingGroup group){auto&c=static_cast<GraphicsCommandList&>(base);Rendering r;r.colors={{target}};c.beginRendering(r);c.setPipeline(p);c.setBindings(group);c.setConstants(bytes(pc));c.draw(3);c.endRendering();};
    graph.addPass("half resolution SSAO",{FrameGraph::read(depth,ResourceState::DepthRead),FrameGraph::write(raw)},[=,this](CommandList&c){draw(c,impl_->raw,impl_->ao,impl_->aoGroup);});
    graph.addPass("depth bilateral SSAO",{FrameGraph::read(raw),FrameGraph::read(depth,ResourceState::DepthRead),FrameGraph::write(filtered)},[=,this](CommandList&c){draw(c,impl_->filtered,impl_->blur,impl_->blurGroup);});
    graph.addPass("AO HDR composite",{FrameGraph::read(hdr),FrameGraph::read(filtered),FrameGraph::read(depth,ResourceState::DepthRead),FrameGraph::write(out)},[=,this](CommandList&c){draw(c,impl_->color,impl_->composite,impl_->compositeGroup);});return out;
}
void ScenePostProcess::cels(Texture coverage){auto&i=*impl_;if(coverage==i.coverage)return;i.coverage=coverage;if(i.sceneHdr)i.bindComposite();}
void ScenePostProcess::look(const Look&l){impl_->look=l;}
void ScenePostProcess::layer(int mode){impl_->layer=std::clamp(mode,0,2);}
void ScenePostProcess::inkPalette(std::span<const std::array<float,3>> colors){auto&i=*impl_;
    decltype(i.inkColors) next{};
    for(size_t k=0;k<colors.size()&&k<inkSlots;++k)next[k]={std::clamp(colors[k][0],0.f,1.f),std::clamp(colors[k][1],0.f,1.f),std::clamp(colors[k][2],0.f,1.f),1};
    if(next==i.inkColors)return;
    i.inkColors=next;i.d.writeBuffer(i.ink,bytes(i.inkColors));
}
void ScenePostProcess::outline(float pixels){impl_->outline=std::isfinite(pixels)?std::clamp(pixels,0.f,8.f):0.f;}
Texture ScenePostProcess::output()const{return impl_->color;}
Texture ScenePostProcess::mask()const{return impl_->filtered;}
}
