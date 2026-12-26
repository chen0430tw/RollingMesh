#include "rme/render/SkinnedRenderer.hpp"
#include "rme/rhi/UploadRing.hpp"
#include "rme/geometry/GeometryLod.hpp"
#include <array>
#include <cstring>
#include <fstream>
#include <filesystem>
#include <stdexcept>
#include <bit>
#include <map>
#include <cmath>
#include <cstdio>
namespace rme {
using namespace rhi;
struct SkinnedRenderer::Impl {
    RenderDevice& d;GltfModel model;Locomotion motion;UploadRing ring;
    Pipeline fill{},outline{},shadow{};Buffer vb{},ib{};std::vector<Texture> textures;std::vector<BindingGroup> groups;
    LocomotionClips clips;Vec3 position{};float yaw=0,scale=1;
    struct Range{uint32_t first=0,count=0;float error=0;};
    std::vector<std::vector<Range>> lods;std::vector<unsigned> selected;
    float poseScale=1,poseTranslation=0,radius=0;bool lodEnabled=true;uint64_t drawnTriangles=0;
    struct Constants {float vp[16];float positionYaw[4];float eye[4];float color[4];float params[4];};
    Impl(RenderDevice&device,LocomotionClips clips):d(device),motion(clips),ring(d,32768),clips(clips){}
    std::vector<uint8_t> shader(const std::string&dir,const char*stage,const char*name="skin"){std::ifstream f(std::filesystem::u8path(dir+"/"+name+"."+stage+(d.backend()==Backend::Vulkan?".vk":".dx")),std::ios::binary);if(!f)throw std::runtime_error("missing RHI skin shader");return {std::istreambuf_iterator<char>(f),{}};}
    void init(const std::string&asset,const std::string&dir){
        if(!asset.empty())model=loadGltf(asset);if(model.vertices.empty()||model.numJoints<=0||model.numJoints>256)throw std::runtime_error("skinned asset needs 1..256 joints: "+asset);
        // Clips the asset does not have: a humanoid gets procedural ones, anything else the nearest it has.
        for(auto clip:{clips.idle,clips.walk,clips.run})if(clip<0)throw std::invalid_argument("locomotion clip outside asset");
        auto has=[&](int clip){return clip<model.animCount;};
        if(model.humanoid){
            // A lone clip is told apart by its legs; it is often just called "Animation".
            if(model.animCount==1&&!(has(clips.idle)&&has(clips.walk)&&has(clips.run)))clips=gltfLegSwing(model,0)>.35f?LocomotionClips{gltfStand,0,0}:LocomotionClips{0,gltfWalk,gltfRun};
            if(!has(clips.idle))clips.idle=gltfStand;
            if(!has(clips.run))clips.run=has(clips.walk)&&clips.walk>=0?clips.walk:gltfRun;
            if(!has(clips.walk))clips.walk=gltfWalk;
        }else{int last=std::max(0,model.animCount-1);clips={std::min(clips.idle,last),std::min(clips.walk,last),std::min(clips.run,last)};}
        motion=Locomotion(clips);
        std::printf("[skin] clips idle=%d walk=%d run=%d%s\n",clips.idle,clips.walk,clips.run,model.humanoid?" humanoid":"");
        vb=d.createBuffer({model.vertices.size()*sizeof(GltfVertex),BufferUsage::Vertex,Memory::DeviceLocal,"skinned vertices"},bytes(model.vertices));
        std::vector<Vertex> geometry(model.vertices.size());std::vector<uint32_t> classes;std::map<std::array<uint32_t,8>,uint32_t> classIds;
        for(size_t index=0;index<model.vertices.size();++index){auto&v=model.vertices[index];auto&out=geometry[index];out.position={v.pos[0],v.pos[1],v.pos[2]};out.normal={v.nrm[0],v.nrm[1],v.nrm[2]};out.uv={v.uv[0],v.uv[1]};radius=std::max(radius,length(out.position));std::array<uint32_t,8> key;for(unsigned j=0;j<4;++j){key[j]=v.j[j];key[j+4]=std::bit_cast<uint32_t>(v.w[j]);}auto [entry,inserted]=classIds.try_emplace(key,uint32_t(classIds.size()));classes.push_back(entry->second);}
        auto packed=model.indices;
        for(auto&p:model.primitives){std::vector<Range> levels{{p.first,p.count,0}};std::span<const uint32_t> source(model.indices.data()+p.first,p.count);for(unsigned cells:{16u,8u,4u}){auto reduced=simplifyGeometry(geometry,source,cells,model.materials.at(p.material).rgba.empty()?1.f:.02f,classes);if(reduced.indices.size()<levels.back().count&&reduced.error>=levels.back().error){levels.push_back({uint32_t(packed.size()),uint32_t(reduced.indices.size()),reduced.error});packed.insert(packed.end(),reduced.indices.begin(),reduced.indices.end());}}lods.push_back(std::move(levels));selected.push_back(0);}
        ib=d.createBuffer({packed.size()*4,BufferUsage::Index,Memory::DeviceLocal,"skinned LOD indices"},bytes(packed));
        PipelineDesc p;p.vertex=shader(dir,"vs");p.pixel=shader(dir,"ps");p.colors={Format::RGBA16Float};p.depth=Format::Depth32;p.constants=sizeof(Constants);p.stride=sizeof(GltfVertex);
        p.attributes={{"POSITION",0,0,offsetof(GltfVertex,pos),VertexFormat::Float3},{"NORMAL",0,1,offsetof(GltfVertex,nrm),VertexFormat::Float3},{"TEXCOORD",0,2,offsetof(GltfVertex,uv),VertexFormat::Float2},{"WEIGHTS",0,3,offsetof(GltfVertex,w),VertexFormat::Float4},{"JOINTS",0,4,offsetof(GltfVertex,j),VertexFormat::UInt4}};
        p.bindings={{0,BindingType::Texture},{1,BindingType::UniformBuffer},{4,BindingType::UniformBuffer},{5,BindingType::Texture},{6,BindingType::UniformBuffer},{7,BindingType::Sampler,{Filter::Nearest,Address::Clamp}},{8,BindingType::Sampler}};p.name="skinned cel";fill=d.createPipeline(p);p.cull=Cull::Front;p.name="skinned outline";outline=d.createPipeline(p);p.cull=Cull::None;p.colors.clear();p.pixel=shader(dir,"ps","skin_depth");p.name="skinned sun depth";shadow=d.createPipeline(p);
        for(auto&m:model.materials){auto image=m.rgba;if(image.empty())image.assign(16,255);textures.push_back(d.createTexture({uint32_t(m.rgba.empty()?2:m.width),uint32_t(m.rgba.empty()?2:m.height),1,1,Format::RGBA8Srgb,TextureUsage::Sampled,"skin albedo"},bytes(image)));}
    }
    ~Impl(){d.graphicsQueue().waitIdle();for(auto g:groups)d.destroy(g);for(auto t:textures)d.destroy(t);if(fill)d.destroy(fill);if(outline)d.destroy(outline);if(shadow)d.destroy(shadow);if(vb)d.destroy(vb);if(ib)d.destroy(ib);gltfFree(model);}
};
SkinnedRenderer::SkinnedRenderer(RenderDevice&d,const std::string&asset,const std::string&dir,LocomotionClips clips):impl_(std::make_unique<Impl>(d,clips)){impl_->init(asset,dir);}
SkinnedRenderer::SkinnedRenderer(RenderDevice&d,GltfModel model,const std::string&dir,LocomotionClips clips):impl_(std::make_unique<Impl>(d,clips)){impl_->model=std::move(model);impl_->init({},dir);}
SkinnedRenderer::~SkinnedRenderer()=default;
void SkinnedRenderer::reset(Vec3 p,float yaw){impl_->position=p;impl_->yaw=yaw;impl_->motion=Locomotion(impl_->clips);std::fill(impl_->selected.begin(),impl_->selected.end(),0);}
void SkinnedRenderer::update(Vec3 p,float yaw,float speed,float dt){impl_->position=p;impl_->yaw=yaw;impl_->motion.update(speed,dt);}
void SkinnedRenderer::place(Vec3 p,float yaw,int clip,float time){
    if(!std::isfinite(yaw)||!std::isfinite(time)||time<0)throw std::invalid_argument("invalid actor pose");
    impl_->position=p;impl_->yaw=yaw;
    auto&a=impl_->motion.animation;a.clip=a.target=clip;a.time=a.targetTime=time;a.fade=0;a.blending=false;
}
void SkinnedRenderer::setScale(float scale){
    if(!std::isfinite(scale)||scale<=0)throw std::invalid_argument("actor scale must be positive");
    impl_->scale=scale;
}
void SkinnedRenderer::prepare(GraphicsCommandList&c,const rs::Lighting&lighting,Texture sunDepth,Buffer sunData){
    auto&i=*impl_;for(auto g:i.groups)i.d.destroy(g);i.groups.clear();i.ring.begin();
    std::vector<float> joints(256*16,0);for(int j=0;j<256;++j)for(int k=0;k<4;++k)joints[j*16+k*5]=1;
    float fit=i.model.fitScale*i.scale;
    if(!i.model.impl){joints[0]=joints[5]=joints[10]=fit;joints[13]=-i.model.baseOffsetY*fit;}
    auto&a=i.motion.animation;gltfPoseBlend(i.model,a.time,a.clip,a.targetTime,a.target,a.alpha(),joints.data(),fit,0,-i.model.baseOffsetY*fit,0);
    i.poseScale=0;i.poseTranslation=0;for(int j=0;j<i.model.numJoints;++j){auto*m=joints.data()+j*16;float norm=0;for(int col=0;col<3;++col)for(int row=0;row<3;++row)norm+=m[col*4+row]*m[col*4+row];i.poseScale=std::max(i.poseScale,std::sqrt(norm));i.poseTranslation=std::max(i.poseTranslation,length(Vec3{m[12],m[13],m[14]}));}
    auto pose=i.ring.upload(bytes(joints),256);auto light=lighting.data();auto ls=i.ring.upload(bytes(light),256);
    for(auto texture:i.textures){Binding b[]{{0,texture},{1,{},pose.buffer,pose.offset,pose.size},{4,{},ls.buffer,ls.offset,ls.size},{5,sunDepth},{6,{},sunData,0,80}};i.groups.push_back(i.d.createBindings(i.outline,b));i.groups.push_back(i.d.createBindings(i.fill,b));i.groups.push_back(i.d.createBindings(i.shadow,b));}
    c.transition(i.vb,BufferState::Vertex);c.transition(i.ib,BufferState::Index);c.transition(pose.buffer,BufferState::UniformRead);
}
void SkinnedRenderer::draw(GraphicsCommandList&c,const float*vp,Vec3 eye,float projectionPixels){
    auto&i=*impl_;Impl::Constants pc{};std::copy_n(vp,16,pc.vp);pc.positionYaw[0]=i.position.x;pc.positionYaw[1]=i.position.y;pc.positionYaw[2]=i.position.z;pc.positionYaw[3]=i.yaw;pc.eye[0]=eye.x;pc.eye[1]=eye.y;pc.eye[2]=eye.z;
    c.setVertexBuffer(i.vb,sizeof(GltfVertex));c.setIndexBuffer(i.ib);
    i.drawnTriangles=0;for(size_t index=0;index<i.lods.size();++index){auto&levels=i.lods[index];unsigned level=0;if(i.lodEnabled){float depth=std::max(.05f,length(eye-i.position)-i.radius*i.poseScale-i.poseTranslation);for(unsigned l=1;l<levels.size();++l)if(levels[l].error*i.poseScale*projectionPixels/depth<=(l<=i.selected[index]?1.15f:.85f))level=l;}i.selected[index]=level;i.drawnTriangles+=levels[level].count/3;}
    // Ink about a pixel wide up close; from afar it stops at 4 mm rather than swallow the figure.
    float ink=std::clamp(1.1f*std::max(.05f,length(eye-i.position-Vec3{0,.9f,0}))/std::max(1.f,projectionPixels),.0004f,.004f);
    for(int pass=i.model.outline?0:1;pass<2;++pass){c.setPipeline(pass==0?i.outline:i.fill);for(size_t index=0;index<i.model.primitives.size();++index){auto&p=i.model.primitives[index];auto&m=i.model.materials.at(p.material);auto&range=i.lods[index][i.selected[index]];std::copy_n(m.color,4,pc.color);pc.params[0]=m.metallic;pc.params[1]=m.roughness;pc.params[2]=m.alphaMask?m.alphaCutoff:.003f;pc.params[3]=pass==0?ink:0;c.setBindings(i.groups.at(p.material*3+pass));c.setConstants(bytes(pc));c.drawIndexed(range.count,1,range.first);}}
}
void SkinnedRenderer::setLodEnabled(bool enabled){impl_->lodEnabled=enabled;}
uint64_t SkinnedRenderer::triangles()const{return impl_->drawnTriangles;}
uint64_t SkinnedRenderer::baseTriangles()const{return impl_->model.indices.size()/3;}
unsigned SkinnedRenderer::lodLevels()const{unsigned result=1;for(auto&levels:impl_->lods)result=std::max(result,unsigned(levels.size()));return result;}
void SkinnedRenderer::drawShadow(GraphicsCommandList&c,const float*vp){auto&i=*impl_;Impl::Constants pc{};std::copy_n(vp,16,pc.vp);pc.positionYaw[0]=i.position.x;pc.positionYaw[1]=i.position.y;pc.positionYaw[2]=i.position.z;pc.positionYaw[3]=i.yaw;c.setPipeline(i.shadow);c.setVertexBuffer(i.vb,sizeof(GltfVertex));c.setIndexBuffer(i.ib);for(auto&p:i.model.primitives){auto&m=i.model.materials.at(p.material);std::copy_n(m.color,4,pc.color);pc.params[2]=m.alphaMask?m.alphaCutoff:.003f;c.setBindings(i.groups.at(p.material*3+2));c.setConstants(bytes(pc));c.drawIndexed(p.count,1,p.first);}}
void SkinnedRenderer::submitted(uint64_t ticket){impl_->ring.submitted(ticket);}
const GltfModel&SkinnedRenderer::model()const{return impl_->model;}
MotionState SkinnedRenderer::motionState()const{return impl_->motion.state();}
}
