#include "rme/platform/PreviewWindow.hpp"
#include "rme/platform/ControlGui.hpp"
#include "rme/render/SceneLighting.hpp"
#include "rme/render/ParticleField.hpp"
#include "rme/editor/EditorAssets.hpp"
#include "rme/editor/Placement.hpp"
#include "rme/editor/ProjectDocument.hpp"
#include "rme/editor/EditHistory.hpp"
#include "rme/avg/AvgCanvas.hpp"
#include "rme/editor/UnityImport.hpp"
#ifdef RME_HAS_MONO
#include "rme/script/MonoHost.hpp"
#endif
#include "rme/editor/Primitives.hpp"
#include "rme/editor/StudioProject.hpp"
#include "rme/editor/EngineSettings.hpp"
#include "rme/stack/StackRenderer.hpp"
#include "rme/geometry/ProceduralMesh.hpp"
#include "rme/io/AtomicFile.hpp"
#include <map>
#include <set>
#include <functional>
#include <iomanip>
#include "rme/net/NetworkView.hpp"
#include "rme/physics/ElasticSurface.hpp"
#define NOMINMAX
#ifdef RME_HAS_PARTICLES
#include "rme/particles/Sparks.hpp"
#endif
#ifdef RME_HAS_MONO
#include "rme/script/MonoHost.hpp"
#include "rme/script/ScriptEditor.hpp"
#include "rme/script/ScriptSession.hpp"
#endif
#ifdef RME_HAS_MMD
#include "rme/mmd/MmdEffect.hpp"
#include "rme/mmd/MmdRenderer.hpp"
#endif
#ifdef RME_HAS_LIVE2D
#include "rme/live2d/Live2DRenderer.hpp"
#endif
#include "rme/asset/AssetImport.hpp"
#include "rme/math/Camera.hpp"
#include "rme/render/FrameGraph.hpp"
#include "rme/rhi/RenderDevice.hpp"
#include "rme/scene/SceneFile.hpp"
#include "rme/runtime/AssetStream.hpp"
#include "rme/runtime/WorldClock.hpp"
#include "rme/runtime/RuntimeWorld.hpp"
#include "rme/runtime/SessionState.hpp"
#include "rme/runtime/LaunchConfig.hpp"
#include "rme/platform/ExportJob.hpp"
#include "rme/audio/Audio.hpp"
#include "rme/script/GameplayApi.hpp"
#include "play_character.hpp"
#include "rme/render/GpuSceneCulling.hpp"
#include "rme/render/ScenePostProcess.hpp"
#include "rme/geometry/GeometryLod.hpp"
#ifdef RME_HAS_PHYSICS
#include "rme/physics/PhysicsWorld.hpp"
#endif
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <unordered_map>
#include <windows.h>
#include <windowsx.h>
#include <imm.h>
#include "rme/platform/WindowsIcon.hpp"
using namespace rme::rhi;
std::string runtimeShaderDirectory=RME_RHI_SHADER_DIR;
std::vector<uint8_t> shader(const char *name, const char *stage, Backend backend)
{
    std::ifstream f(std::filesystem::u8path(std::string(runtimeShaderDirectory) + "/" + name + "." + stage +
                        (backend == Backend::Vulkan ? ".vk" : ".dx")),
                    std::ios::binary);
    if (!f)
        throw std::runtime_error("missing RHI shader");
    return {std::istreambuf_iterator<char>(f), {}};
}
struct PC
{
    float mvp[16]{};
    float tint[4]{1, 1, 1, 1}, eye[4]{}, material[4]{0, .6f, 0, 0};
    // RollingAnime 色指定 of this draw's material: packed shadow colour, packed border and
    // highlight (0 = the project's own), ink palette slot (0 = the project's line colour).
    float anime[4]{};
};
struct SunData{float matrix[16]{};float config[4]{2048,.0007f,.85f,-1};};
SunData sunData(const rme::rs::Lighting&lights,bool enabled){SunData data;rme::Vec3 direction{.35f,.55f,.45f};if(enabled)for(size_t i=0;i<lights.lights.size();++i)if(lights.lights[i].enabled&&lights.lights[i].directional){direction=lights.lights[i].direction;data.config[3]=float(i);break;}direction=rme::normalize(direction);auto right=rme::normalize(rme::cross(std::abs(direction.y)>.99f?rme::Vec3{1,0,0}:rme::Vec3{0,1,0},direction));auto up=rme::cross(direction,right);constexpr float extent=24,range=100;for(int col=0;col<3;++col){float r=col==0?right.x:col==1?right.y:right.z,u=col==0?up.x:col==1?up.y:up.z,z=col==0?direction.x:col==1?direction.y:direction.z;data.matrix[col*4]=r/extent;data.matrix[col*4+1]=u/extent;data.matrix[col*4+2]=-z/range;}data.matrix[14]=.5f;data.matrix[15]=1;return data;}
struct Draw
{
    Buffer vertex, index;
    BindingGroup binding;
    uint32_t first = 0, count = 0;
    PC pc;
    rme::GpuDrawCandidate candidate;
    BindingGroup shadowBinding;
};
std::string lower(std::string s)
{
    for (char &c : s)
        c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
class Scene
{
    struct Batch {
        uint64_t owner=0;bool moving=false; // moving: vertices in upload memory, rewritten as the object moves
        std::vector<Draw> draws;
        std::vector<Buffer> buffers;
        std::vector<Texture> textures;
        std::vector<BindingGroup> bindings;
    };
    RenderDevice& d;
    rme::GpuSceneCulling culling;
    std::unordered_map<uint64_t,rme::editor::Object> baselineObjects;
    std::unordered_map<size_t,uint64_t> jobActors;
    Batch base;
    // Floor: the boxes whose top sits at the scene's floor height, kept apart from the rest of
    // the scene so the project can recolour them or stretch an image over them.
    Batch floor;std::vector<rme::SceneItem> floorBoxes;bool floorColored=false;rme::Color floorColor{1,1,1,1};rme::TxdTexture floorImage;
    std::unordered_map<uint64_t,Batch> edited;
    std::unordered_map<uint64_t,rme::editor::Object> renderedObjects;
    Batch lightMarkers;
    Batch selectionLines;uint64_t outlineRevision=UINT64_MAX;
    std::unordered_map<std::string,rme::stream::Asset> sources;

    std::unordered_map<size_t,Batch> resident;
    std::unique_ptr<rme::stream::AssetStream> stream;
    rme::stream::Options streamOptions;
    rme::time::DistanceSchedule interestSchedule;
    uint64_t distanceScans=0;
    unsigned maxUploads=0,oversized=0;
    uint64_t maxUploadBytes=0,seenFailures=0;
    bool closed=false,forceInterest=false;
    void release(Batch& b) {
        for(auto h:b.bindings)d.destroy(h);
        for(auto h:b.textures)d.destroy(h);
        for(auto h:b.buffers)d.destroy(h);
        b={};
    }
    void buildFloor(){
        d.graphicsQueue().waitIdle();release(floor);rme::ImportedModel m;bool image=!floorImage.rgba.empty();
        for(auto&b:floorBoxes)rme::appendBox(m.mesh,b.position,b.halfExtent,image?rme::Color{1,1,1,1}:floorColored?floorColor:b.color);
        if(m.mesh.triangles.empty())return;
        std::vector<rme::TxdTexture> images;
        if(image){auto t=floorImage;t.name="floor image";images.push_back(std::move(t));m.surfaces.push_back({0,uint32_t(m.mesh.triangles.size()*3),"floor image"});}
        add(floor,m,images);
    }
public:
    bool editorScene=false,gpuDriven=true,lodEnabled=true,sunEnabled=true;
    rme::editor::PlacementScene placements;
    Pipeline pipeline,litPipeline;
    Buffer lightBuffer,sunBuffer;Texture sunTexture;Pipeline shadowPipeline;SunData sun;
    rme::rs::Lighting lights;
    Texture white;
    std::vector<rme::AABB> colliders;
    Scene(RenderDevice &device,bool shadows=true) : d(device),culling(device,runtimeShaderDirectory),sunEnabled(shadows)
    {
        PipelineDesc pd;
        pd.vertex = shader("scene", "vs", d.backend());
        pd.pixel = shader("scene", "ps", d.backend());
        pd.colors = {Format::RGBA16Float};
        pd.depth = Format::Depth32;
        pd.constants = sizeof(PC);
        pd.stride = sizeof(rme::Vertex);
        pd.attributes = {{"POSITION", 0, 0, offsetof(rme::Vertex, position), VertexFormat::Float3},
                         {"NORMAL", 0, 1, offsetof(rme::Vertex, normal), VertexFormat::Float3},
                         {"COLOR", 0, 2, offsetof(rme::Vertex, color), VertexFormat::Float4},
                         {"TEXCOORD", 0, 3, offsetof(rme::Vertex, uv), VertexFormat::Float2}};
        pd.bindings = {{0, BindingType::Texture}, {8, BindingType::Sampler}};
        pipeline = d.createPipeline(pd);
        auto lightData=lights.data();lightBuffer=d.createBuffer({sizeof(lightData),BufferUsage::Uniform,Memory::DeviceLocal,"scene lights"},bytes(lightData));
        sun=sunData(lights,sunEnabled);sunBuffer=d.createBuffer({sizeof(sun),BufferUsage::Uniform,Memory::DeviceLocal,"sun projection"},bytes(sun));sunTexture=d.createTexture({2048,2048,1,1,Format::Depth32,TextureUsage::Depth|TextureUsage::Sampled,"directional shadow"});
        pd.vertex=shader("scene_shadow_lit","vs",d.backend());pd.pixel=shader("scene_shadow_lit","ps",d.backend());pd.bindings.push_back({4,BindingType::UniformBuffer});pd.bindings.push_back({5,BindingType::Texture});pd.bindings.push_back({6,BindingType::UniformBuffer});pd.bindings.push_back({7,BindingType::Sampler,{Filter::Nearest,Address::Clamp}});litPipeline=d.createPipeline(pd);
        pd.vertex=shader("scene_shadow","vs",d.backend());pd.pixel=shader("scene_shadow","ps",d.backend());pd.colors.clear();pd.constants=64;pd.bindings={{0,BindingType::Texture},{8,BindingType::Sampler}};shadowPipeline=d.createPipeline(pd);
        std::vector<uint8_t> w(16, 255);
        white = d.createTexture({2, 2, 1, 1, Format::RGBA8, TextureUsage::Sampled, "white"}, bytes(w));
    }
    void add(Batch& out,const rme::ImportedModel &m,const std::vector<rme::TxdTexture> &images,
             bool toon=false,float metallic=0,float roughness=.6f,std::array<float,3> anime={0,0,0},bool moving=false)
    {
        if (m.mesh.vertices.empty() || m.mesh.triangles.empty())
            return;
        std::vector<uint32_t> indices;
        for (auto &t : m.mesh.triangles)
            indices.insert(indices.end(), {t.a, t.b, t.c});
        auto surfaces=m.surfaces;if(surfaces.empty())surfaces.push_back({0,uint32_t(indices.size()),""});
        std::vector<rme::GpuDrawCandidate> candidates;
        for(auto&s:surfaces){
            if(uint64_t(s.firstIndex)+s.indexCount>indices.size()||s.indexCount%3)throw std::invalid_argument("invalid surface indices");
            auto source=std::vector<uint32_t>(indices.begin()+s.firstIndex,indices.begin()+s.firstIndex+s.indexCount);
            rme::GpuDrawCandidate candidate;candidate.minimum={INFINITY,INFINITY,INFINITY,0};candidate.maximum={-INFINITY,-INFINITY,-INFINITY,1};candidate.ranges[0]={s.indexCount,s.firstIndex,0,0};
            for(auto id:source){auto p=m.mesh.vertices.at(id).position;for(int k=0;k<3;++k){float v=k==0?p.x:k==1?p.y:p.z;candidate.minimum[k]=std::min(candidate.minimum[k],v);candidate.maximum[k]=std::max(candidate.maximum[k],v);}}
            unsigned level=1;
            if(source.size()>=300)for(unsigned cells:{64u,32u,16u}){auto lod=rme::simplifyGeometry(m.mesh.vertices,source,cells);if(lod.indices.size()<candidate.ranges[level-1][0]&&lod.error>=candidate.errors[level-1]){candidate.ranges[level]={uint32_t(lod.indices.size()),uint32_t(indices.size()),0,0};candidate.errors[level]=lod.error;indices.insert(indices.end(),lod.indices.begin(),lod.indices.end());++level;}}
            candidate.maximum[3]=float(level);candidates.push_back(candidate);
        }
        auto vb = d.createBuffer(
            {m.mesh.vertices.size() * sizeof(rme::Vertex), BufferUsage::Vertex, moving?Memory::Upload:Memory::DeviceLocal, "scene vertices"},
            bytes(m.mesh.vertices));
        out.buffers.push_back(vb);out.moving=moving;
        auto ib = d.createBuffer({indices.size() * 4, BufferUsage::Index, Memory::DeviceLocal, "scene indices"},
                                 bytes(indices));
        out.buffers.push_back(ib);
        std::unordered_map<std::string, BindingGroup> groups;
        std::unordered_map<std::string, Texture> textureHandles;
        size_t surfaceIndex=0;
        for (auto &s : surfaces)
        {
            Texture texture = white;
            std::string name = lower(s.texture);
            BindingGroup group;
            auto found = groups.find(name);
            if (found != groups.end())
                group = found->second;
            else
            {
                for (auto &image : images)
                    if (!image.rgba.empty() && lower(image.name) == name)
                    {
                        uint32_t mips = 1;
                        for (uint32_t n = std::max(image.width, image.height); n > 1; n /= 2)
                            ++mips;
                        texture = d.createTexture({uint32_t(image.width), uint32_t(image.height), mips, 1,
                                                   Format::RGBA8Srgb, TextureUsage::Sampled, name},
                                                  bytes(image.rgba));
                        out.textures.push_back(texture);
                        break;
                    }
                Binding b[]{{0,texture},{4,{},lightBuffer,0,sizeof(rme::rs::LightData)},{5,sunTexture},{6,{},sunBuffer,0,sizeof(SunData)}};
                group = d.createBindings(litPipeline,b);
                out.bindings.push_back(group);
                groups[name] = group;
                textureHandles[name] = texture;
            }
            Draw draw{vb, ib, group, s.firstIndex, s.indexCount};
            draw.pc.tint[0] = s.color.r;
            draw.pc.tint[1] = s.color.g;
            draw.pc.tint[2] = s.color.b;
            draw.pc.material[0] = metallic;
            draw.pc.material[1] = roughness;
            draw.pc.material[2] = toon ? 1.f : 0.f;
            draw.pc.anime[0] = anime[0];
            draw.pc.anime[1] = anime[1];
            draw.pc.anime[2] = anime[2];
            Binding shadowBinding{0,textureHandles.at(name)};draw.shadowBinding=d.createBindings(shadowPipeline,std::span(&shadowBinding,1));out.bindings.push_back(draw.shadowBinding);
            draw.candidate=candidates.at(surfaceIndex++);
            out.draws.push_back(draw);
        }
    }

    ~Scene() { shutdown(); }
    void shutdown() {
        if(closed)return;closed=true;
        culling.shutdown();
        stream.reset(); // Join CPU work before destroying its captured scene data.
        for(auto& [_,b]:resident)release(b);resident.clear();release(base);
        release(floor);for(auto&[_,batch]:edited)release(batch);edited.clear();sources.clear();
        release(lightMarkers);release(selectionLines);release(ghosts);d.destroy(shadowPipeline);d.destroy(sunBuffer);d.destroy(sunTexture);d.destroy(white);d.destroy(litPipeline);d.destroy(lightBuffer);d.destroy(pipeline);
    }
    void load(const std::string& path,rme::stream::Options options,bool editing=false) {
        if(editing){loadEditorScene(path,options);return;}

        options.validate();streamOptions=options;interestSchedule=rme::time::DistanceSchedule(options.updateInterval,options.lookahead);
        if(!options.enabled) {
            rme::Level level;if(!rme::loadScene(path,level))throw std::runtime_error("cannot load scene: "+path);
            rme::ImportedModel geometry;geometry.mesh=std::move(level.renderMesh);colliders=level.colliders;add(base,geometry,{});
            for(auto& pp:level.props) {
                rme::SceneItem item;item.type=pp.gimi?rme::SceneItemType::Gimi:rme::SceneItemType::Prop;
                item.asset=pp.dff;item.texture=pp.txd;item.position=pp.pos;item.fit=pp.fit;item.metallic=pp.metallic;
                item.roughness=pp.roughness;item.yawDegrees=pp.yaw*180.f/3.14159265f;
                try { auto data=rme::stream::loadAsset(item,level.floorY);add(base,data.model,data.images,data.toon,data.metallic,data.roughness); }
                catch(const std::exception& e) { std::cerr<<"[asset] "<<e.what()<<std::endl; }
            }
            std::cout<<"[RHI] "<<base.draws.size()<<" material draws loaded"<<std::endl;return;
        }
        rme::SceneDocument document;
        if(!rme::readSceneDocument(path,document))throw std::runtime_error("cannot read scene: "+path);
        auto jobs=std::make_shared<std::vector<rme::SceneItem>>();std::vector<rme::Vec3> centers;
        rme::SceneDocument pinned=document;pinned.items.clear();
        for(auto& item:document.items) {
            if(item.type==rme::SceneItemType::Box)pinned.items.push_back(item);
            else {jobs->push_back(item);centers.push_back(item.position);}
        }
        rme::Level level;if(!rme::buildScene(pinned,level))throw std::runtime_error("invalid scene");
        rme::ImportedModel geometry;geometry.mesh=std::move(level.renderMesh);colliders=level.colliders;add(base,geometry,{});
        stream=std::make_unique<rme::stream::AssetStream>(centers,options,[jobs,floor=document.floorY](size_t id) {
            return rme::stream::loadAsset(jobs->at(id),floor);
        });
        std::cout<<"[stream] assets="<<jobs->size()<<" gpu_budget="<<options.gpuBudget<<" ready_budget="<<options.readyBudget<<std::endl;
    }
    uint64_t sceneActor(const rme::SceneItem& item,float floor) {
        rme::editor::Object o;o.kind="model";o.source=rme::editor::utf8(std::filesystem::absolute(std::filesystem::u8path(item.asset)).lexically_normal());o.name=rme::editor::utf8(std::filesystem::u8path(o.source).filename());o.import=item;o.import->asset=o.source;o.import->position={};
        if(!item.texture.empty())o.import->texture=rme::editor::utf8(std::filesystem::absolute(std::filesystem::u8path(item.texture)).lexically_normal());
        o.placement.position={item.position.x,floor,item.position.z};o.localBounds={{-item.fit*.5f,0,-item.fit*.5f},{item.fit*.5f,item.fit,item.fit*.5f}};
        auto id=placements.add(o);o.id=id;baselineObjects[id]=o;return id;
    }
    void sceneBounds(uint64_t id,const rme::stream::Asset& data) {
        if(!id)return;auto o=placements.object(id);auto b=rme::meshAABB(data.model.mesh);auto original=baselineObjects.at(id).placement;rme::editor::Placement inverse{{},-original.yaw,1/original.scale};b={{INFINITY,INFINITY,INFINITY},{-INFINITY,-INFINITY,-INFINITY}};for(auto&v:data.model.mesh.vertices){auto p=inverse.point(v.position-original.position);b.mn={std::min(b.mn.x,p.x),std::min(b.mn.y,p.y),std::min(b.mn.z,p.z)};b.mx={std::max(b.mx.x,p.x),std::max(b.mx.y,p.y),std::max(b.mx.z,p.z)};}o.localBounds=b;baselineObjects[id].localBounds=o.localBounds;placements.replace(id,std::move(o));
    }
    void loadBackground(const std::string& path) {
        rme::SceneDocument document;if(!rme::readSceneDocument(path,document))throw std::runtime_error("项目的背景场景无法读取: "+path);
        std::erase_if(document.items,[](auto&i){return i.type!=rme::SceneItemType::Box;});
        floorBoxes.clear();std::erase_if(document.items,[&](auto&i){if(std::abs(i.position.y+i.halfExtent.y-document.floorY)>.05f)return false;floorBoxes.push_back(i);return true;});
        rme::Level level;if(!rme::buildScene(document,level))throw std::runtime_error("无效背景场景");rme::ImportedModel m;m.mesh=std::move(level.renderMesh);colliders=level.colliders;add(base,m,{});editorScene=true;
        for(auto&b:floorBoxes)if(b.solid)colliders.push_back({b.position-b.halfExtent,b.position+b.halfExtent});
        buildFloor();
    }
    void loadEditorScene(const std::string& path,rme::stream::Options options) {
        editorScene=true;options.validate();streamOptions=options;interestSchedule=rme::time::DistanceSchedule(options.updateInterval,options.lookahead);
        rme::SceneDocument document;if(!rme::readSceneDocument(path,document))throw std::runtime_error("无法读取编辑场景: "+path);
        loadBackground(path);auto jobs=std::make_shared<std::vector<rme::SceneItem>>();std::vector<rme::Vec3> centers;
        for(auto&item:document.items)if(item.type!=rme::SceneItemType::Box&&item.type!=rme::SceneItemType::Actor){auto id=sceneActor(item,document.floorY);if(options.enabled){jobActors[jobs->size()]=id;jobs->push_back(item);centers.push_back(item.position);}else {try{auto data=rme::stream::loadAsset(item,document.floorY);Batch batch;batch.owner=id;add(batch,data.model,data.images,data.toon,data.metallic,data.roughness);resident.emplace(resident.size(),std::move(batch));sceneBounds(id,data);}catch(const std::exception&e){std::cerr<<"[asset] "<<e.what()<<std::endl;}}}
        if(options.enabled){stream=std::make_unique<rme::stream::AssetStream>(centers,options,[jobs,floor=document.floorY](size_t id){return rme::stream::loadAsset(jobs->at(id),floor);});std::cout<<"[stream] assets="<<jobs->size()<<" gpu_budget="<<options.gpuBudget<<" ready_budget="<<options.readyBudget<<std::endl;}
        std::cout<<"[editor-scene] selectable_models="<<placements.objects().size()<<std::endl;
    }
    void loadProject(const std::string&path,std::vector<rme::editor::Object> objects,std::vector<uint64_t> selection,rme::stream::Options options,bool included=true){
        if(included)loadBackground(path);else load(path,options,false);placements.restore(std::move(objects),std::move(selection));options.validate();streamOptions=options;interestSchedule=rme::time::DistanceSchedule(options.updateInterval,options.lookahead);
        if(!options.enabled){syncPlacements();return;}
        auto jobs=std::make_shared<std::vector<rme::editor::Object>>();std::vector<rme::Vec3> centers;for(auto&o:placements.objects())if(o.kind=="model"){baselineObjects[o.id]=o;jobActors[jobs->size()]=o.id;jobs->push_back(o);centers.push_back(o.placement.position);}
        stream=std::make_unique<rme::stream::AssetStream>(centers,options,[jobs](size_t id){return rme::editor::loadPlacedModel(jobs->at(id));});
    }
    void swapContent(Scene& other) {
        if(&d!=&other.d)throw std::logic_error("cannot exchange rendering devices");using std::swap;
        swap(base,other.base);swap(floor,other.floor);swap(floorBoxes,other.floorBoxes);swap(floorColored,other.floorColored);swap(floorColor,other.floorColor);swap(floorImage,other.floorImage);swap(edited,other.edited);swap(renderedObjects,other.renderedObjects);swap(lightMarkers,other.lightMarkers);swap(selectionLines,other.selectionLines);swap(outlineRevision,other.outlineRevision);swap(sources,other.sources);swap(resident,other.resident);swap(stream,other.stream);swap(streamOptions,other.streamOptions);swap(interestSchedule,other.interestSchedule);swap(distanceScans,other.distanceScans);swap(maxUploads,other.maxUploads);swap(oversized,other.oversized);swap(maxUploadBytes,other.maxUploadBytes);swap(seenFailures,other.seenFailures);swap(forceInterest,other.forceInterest);swap(placements,other.placements);swap(litPipeline,other.litPipeline);swap(lightBuffer,other.lightBuffer);swap(lights,other.lights);swap(pipeline,other.pipeline);swap(shadowPipeline,other.shadowPipeline);swap(sunBuffer,other.sunBuffer);swap(sunTexture,other.sunTexture);swap(sun,other.sun);swap(white,other.white);swap(colliders,other.colliders);swap(baselineObjects,other.baselineObjects);swap(jobActors,other.jobActors);swap(editorScene,other.editorScene);
    }

    void update(rme::Vec3 focus,const rme::time::Frame& clock,double latency=0) {
        if(!stream)return;
        auto interest=interestSchedule.sample(clock.real,focus,latency);
        if(interest.due||forceInterest){stream->update(focus,interest.predicted);++distanceScans;forceInterest=false;}
        for(auto id:stream->evictions()) {release(resident.at(id));resident.erase(id);stream->evicted(id);if(streamOptions.report)std::cout<<"[stream] evicted="<<id<<std::endl;}
        uint64_t bytes=0;unsigned uploaded=0;
        for(;uploaded<streamOptions.uploadsPerFrame;++uploaded) {
            auto ready=stream->takeReady(bytes<streamOptions.uploadBudget?streamOptions.uploadBudget-bytes:0,uploaded==0);
            if(!ready)break;
            Batch batch;
            try {
                auto& data=ready->asset;add(batch,data.model,data.images,data.toon,data.metallic,data.roughness);
                if(editorScene&&jobActors.contains(ready->id)){batch.owner=jobActors.at(ready->id);if(std::any_of(placements.objects().begin(),placements.objects().end(),[&](auto&o){return o.id==batch.owner;}))sceneBounds(batch.owner,data);}
                resident.emplace(ready->id,std::move(batch));stream->uploaded(ready->id);if(streamOptions.report)std::cout<<"[stream] uploaded="<<ready->id<<" bytes="<<ready->bytes<<std::endl;
                bytes+=ready->bytes;if(ready->bytes>streamOptions.uploadBudget)++oversized;
            }catch(const std::exception& e){release(batch);stream->failed(ready->id,e.what());}
            if(bytes>=streamOptions.uploadBudget){++uploaded;break;}
        }
        maxUploads=std::max(maxUploads,uploaded);maxUploadBytes=std::max(maxUploadBytes,bytes);
        auto stats=stream->statistics();
        if(stats.failed!=seenFailures) {
            seenFailures=stats.failed;auto entries=stream->entries();
            for(size_t i=0;i<entries.size();++i)if(!entries[i].error.empty())std::cerr<<"[stream-error] id="<<i<<" "<<entries[i].error<<std::endl;
        }
    }
    const rme::stream::Options& streamConfig() const {return streamOptions;}
    rme::stream::Statistics streamState() const {return stream?stream->statistics():rme::stream::Statistics{};}
    void setStreamRange(float load,float unload) {
        if(!stream)throw std::runtime_error("需要 --stream 启用流式加载");
        stream->setDistances(load,unload);streamOptions.loadRadius=load;streamOptions.unloadRadius=unload;forceInterest=true;
    }
    void report() const {
        if(!stream)return;auto s=stream->statistics();
        std::cout<<"[stream-result] decoded="<<s.decoded<<" uploaded="<<s.uploaded<<" resident="<<s.resident<<" evicted="<<s.evicted
            <<" failed="<<s.failed<<" suppressed="<<s.suppressed<<" queued="<<s.queued<<" loading="<<s.loading<<" ready="<<s.ready
            <<" ready_peak="<<s.peakReadyBytes<<" gpu_peak="<<s.peakResidentBytes<<" max_uploads="<<maxUploads
            <<" max_upload_bytes="<<maxUploadBytes<<" oversized="<<oversized<<" distance_scans="<<distanceScans<<std::endl;
    }
    // Model-space data (no placement) for 2.5D baking, and the key a bake is cached under.
    std::string stackKey(const rme::editor::Object& object,const rme::stack::Options& o) {
        std::ostringstream k;k<<object.source;
        if(object.import){auto&i=*object.import;k<<'|'<<i.asset<<'|'<<i.texture<<'|'<<i.fit<<'|'<<i.yawDegrees<<'|'<<i.color.r<<'|'<<i.color.g<<'|'<<i.color.b;}
        if(object.material){auto&m=*object.material;k<<"|m"<<m.color[0]<<','<<m.color[1]<<','<<m.color[2]<<','<<m.color[3]<<','<<m.texture;}
        k<<"|v"<<o.voxel<<'|'<<o.maxSize<<(o.sideScroll?"|side":"");return k.str();
    }
    rme::stream::Asset dataFor(const rme::editor::Object& object,bool placed) {
        if(placed)return dataFor(object);
        auto unplaced=object;unplaced.placement={};return dataFor(unplaced);
    }
    bool hideModels=false;
    bool forceToon=false,hideOverlays=false; // RollingAnime: cel shading everywhere; no gizmos in exported frames
    float toonShade=0,toonShape=0;           // RollingAnime 色指定, stamped into every light upload
    std::vector<std::array<float,3>> inkColors; // line colours of the materials that bring their own
    bool showLightMarkers=true;   // editor-only light gizmos; off in Play and in exported games
    rme::stream::Asset dataFor(const rme::editor::Object& object) {
        std::ostringstream recipe;recipe<<object.source;
        if(object.import){auto&i=*object.import;recipe<<'|'<<i.asset<<'|'<<i.texture<<'|'<<i.fit<<'|'<<i.yawDegrees<<'|'<<i.metallic<<'|'<<i.roughness<<'|'<<i.color.r<<'|'<<i.color.g<<'|'<<i.color.b;}
        auto key=recipe.str();if(!sources.contains(key))sources[key]=rme::editor::loadModel(object);auto data=sources.at(key);
        if(object.material){auto&m=*object.material;data.metallic=m.metallic;data.roughness=m.roughness;
            if(data.model.surfaces.empty())data.model.surfaces.push_back({0,uint32_t(data.model.mesh.triangles.size()*3),""});
            for(auto&s:data.model.surfaces){s.color={m.color[0],m.color[1],m.color[2],m.color[3]};s.texture=m.texture;}
            data.images.clear();if(!m.texture.empty()){auto t=rme::editor::loadTexture(m.texture);t.name=m.texture;data.images.push_back(std::move(t));}
        }
        for(auto&v:data.model.mesh.vertices){v.position=object.placement.point(v.position);v.normal=object.placement.normal(v.normal);}
        return data;
    }
    // RollingAnime 色指定 (packed as the shader reads it) of an object's own material.
    std::array<float,3> animeOf(const rme::editor::Object&o)const{
        std::array<float,3> out{0,0,0};if(!o.material)return out;auto&m=*o.material;
        if(m.toon){auto b=[](float x){return std::round(std::clamp(x,0.f,1.f)*255);};
            out[0]=b(m.shadow[0])+b(m.shadow[1])*256+b(m.shadow[2])*65536;
            out[1]=(std::round((std::clamp(m.threshold,-1.f,1.f)+1)*500)+1)*1024+std::round(std::clamp(m.highlight,0.f,1.f)*1000);}
        if(m.inked)for(size_t i=0;i<inkColors.size();++i)if(inkColors[i]==m.ink){out[2]=float(i+1);break;}
        return out;
    }
    // Line colours of the materials that bring their own, in the order the slots go out. A
    // change moves the slots, so everything is drawn again.
    void collectInk(){
        std::vector<std::array<float,3>> next;
        for(auto&o:placements.objects())if(o.material&&o.material->inked&&next.size()<rme::ScenePostProcess::inkSlots)
            if(std::find(next.begin(),next.end(),o.material->ink)==next.end())next.push_back(o.material->ink);
        if(next==inkColors)return;
        inkColors=std::move(next);renderedObjects.clear();
    }
    void syncPlacements() {
        collectInk();
        std::unordered_map<uint64_t,Batch> replacements;bool idle=false;
        try {for(auto&o:placements.objects())if(o.kind=="model") {
            if(!edited.contains(o.id)&&baselineObjects.contains(o.id)&&sameObject(baselineObjects.at(o.id),o))continue;
            auto prior=renderedObjects.find(o.id);if(prior!=renderedObjects.end()&&sameObject(prior->second,o))continue;
            // Only moved or turned: from the second move on, the vertices are rewritten in place. A script
            // moves objects every tick, and rebuilding their buffers and bindings each time is far too slow.
            auto before=prior!=renderedObjects.end()?&prior->second:baselineObjects.contains(o.id)?&baselineObjects.at(o.id):nullptr;
            bool moved=false;if(before&&before->placement.scale==o.placement.scale){auto same=*before;same.placement=o.placement;moved=sameObject(same,o);}
            auto data=dataFor(o);
            if(moved&&edited.contains(o.id)&&edited.at(o.id).moving){
                if(!idle){d.graphicsQueue().waitIdle();idle=true;}
                auto&b=edited.at(o.id);auto&mesh=data.model.mesh;d.writeUploadBuffer(b.buffers.front(),bytes(mesh.vertices));
                for(auto&draw:b.draws){auto&c=draw.candidate;for(int k=0;k<3;++k){c.minimum[k]=INFINITY;c.maximum[k]=-INFINITY;}
                    for(uint32_t t=draw.first/3;t<(draw.first+draw.count)/3;++t)for(auto id:{mesh.triangles[t].a,mesh.triangles[t].b,mesh.triangles[t].c}){auto p=mesh.vertices[id].position;float v[]{p.x,p.y,p.z};for(int k=0;k<3;++k){c.minimum[k]=std::min(c.minimum[k],v[k]);c.maximum[k]=std::max(c.maximum[k],v[k]);}}}
                renderedObjects[o.id]=o;continue;
            }
            auto&b=replacements[o.id];b.owner=o.id;add(b,data.model,data.images,data.toon,data.metallic,data.roughness,animeOf(o),moved);
        }}catch(...){for(auto&[_,b]:replacements)release(b);throw;}
        if(!replacements.empty()){d.graphicsQueue().waitIdle();for(auto&[id,b]:replacements){if(edited.contains(id))release(edited.at(id));edited[id]=std::move(b);renderedObjects[id]=placements.object(id);}}
        for(auto i=edited.begin();i!=edited.end();) {bool exists=std::any_of(placements.objects().begin(),placements.objects().end(),[&](auto&o){return o.id==i->first;});if(!exists){d.graphicsQueue().waitIdle();release(i->second);renderedObjects.erase(i->first);i=edited.erase(i);}else ++i;}
    }
    static bool sameObject(const rme::editor::Object&a,const rme::editor::Object&b){
        auto x=a.placement,y=b.placement;if(a.source!=b.source||x.position.x!=y.position.x||x.position.y!=y.position.y||x.position.z!=y.position.z||x.yaw!=y.yaw||x.scale!=y.scale||bool(a.material)!=bool(b.material))return false;
        if(a.material)return *a.material==*b.material;return true;
    }
    void forgetSource(const std::string& path){sources.erase(path);}
    uint64_t importModel(const std::string& path) {
        if(!sources.contains(path))sources[path]=rme::editor::loadModel(path);
        rme::editor::Object object;object.source=path;object.name=rme::editor::utf8(std::filesystem::u8path(path).filename());object.localBounds=rme::meshAABB(sources.at(path).model.mesh);
        auto id=placements.add(object);try{syncPlacements();}catch(...){placements.remove(id);throw;}placements.select(std::span(&id,1));return id;
    }
    void material(const rme::editor::Material& material) {
        material.validate();if(placements.selected().empty())throw std::runtime_error("请先选择静态模型");
        auto old=placements;try{for(auto id:placements.selected()){auto o=placements.object(id);if(o.kind!="model")throw std::runtime_error("材质修改仅适用于静态模型");o.material=material;placements.replace(id,std::move(o));}syncPlacements();}catch(...){placements=std::move(old);throw;}
    }
    void selectionOutline() {
        if(outlineRevision==placements.revision())return;
        if(placements.selected().empty()&&selectionLines.draws.empty()){outlineRevision=placements.revision();return;}
        auto cube=rme::makeCubeMesh();rme::ImportedModel lines;
        auto rod=[&](rme::Vec3 center,rme::Vec3 extent){uint32_t base=uint32_t(lines.mesh.vertices.size());for(auto v:cube.vertices){v.position={v.position.x*extent.x+center.x,v.position.y*extent.y+center.y,v.position.z*extent.z+center.z};v.color={.05f,.95f,1,1};lines.mesh.vertices.push_back(v);}for(auto t:cube.triangles){t.a+=base;t.b+=base;t.c+=base;lines.mesh.triangles.push_back(t);}};
        for(auto id:placements.selected()){auto b=rme::editor::worldBounds(placements.object(id));auto half=(b.mx-b.mn)*.5f,center=(b.mx+b.mn)*.5f;float t=.012f;
            for(int a:{-1,1})for(int c:{-1,1}){rod({center.x,center.y+a*half.y,center.z+c*half.z},{half.x,t,t});rod({center.x+a*half.x,center.y,center.z+c*half.z},{t,half.y,t});rod({center.x+a*half.x,center.y+c*half.y,center.z},{t,t,half.z});}}
        Batch candidate;try{add(candidate,lines,{});}catch(...){release(candidate);throw;}for(auto&draw:candidate.draws)draw.pc.material[3]=1;
        d.graphicsQueue().waitIdle();release(selectionLines);selectionLines=std::move(candidate);outlineRevision=placements.revision();
    }

    void setLights(const rme::rs::Lighting&given){auto s=given;s.toonShade=toonShade;s.toonShape=toonShape;auto data=s.data();d.writeBuffer(lightBuffer,bytes(data));lights=s;sun=sunData(s,sunEnabled);d.writeBuffer(sunBuffer,bytes(sun));
      rme::ImportedModel markers;for(auto&l:s.lights)if(l.enabled&&l.intensity>0){uint32_t first=uint32_t(markers.mesh.vertices.size());for(unsigned i=0;i<8;++i){rme::Vertex v;v.position=l.position+rme::Vec3{(i&1)?.08f:-.08f,(i&2)?.08f:-.08f,(i&4)?.08f:-.08f};v.color={l.color[0]*2,l.color[1]*2,l.color[2]*2,1};markers.mesh.vertices.push_back(v);}const uint32_t faces[]{0,2,1,1,2,3,4,5,6,5,7,6,0,1,4,1,5,4,2,6,3,3,6,7,0,4,2,2,4,6,1,3,5,3,7,5};for(unsigned i=0;i<36;i+=3)markers.mesh.triangles.push_back({first+faces[i],first+faces[i+1],first+faces[i+2],0});}
      Batch next;if(!markers.mesh.vertices.empty())add(next,markers,{});for(auto&draw:next.draws)draw.pc.material[3]=1;release(lightMarkers);lightMarkers=std::move(next);
    }
    Batch ghosts;std::string ghostKey; // RollingAnime onion skin
    // Ghost copies of objects (placement as given) in flat tints; rebuilt only when they change.
    void setGhosts(const std::vector<std::pair<rme::editor::Object,std::array<float,3>>>& list){
        std::ostringstream k;for(auto&[o,c]:list){auto&p=o.placement;k<<o.id<<' '<<o.source<<' '<<p.position.x<<' '<<p.position.y<<' '<<p.position.z<<' '<<p.yaw<<' '<<p.scale<<' '<<c[0]<<' '<<c[1]<<' '<<c[2]<<'|';}
        if(k.str()==ghostKey)return;
        Batch next;
        try{for(auto&[o,c]:list){auto data=dataFor(o);auto first=next.draws.size();add(next,data.model,{},false,0,1);for(auto i=first;i<next.draws.size();++i){auto&dr=next.draws[i];dr.pc.tint[0]=c[0];dr.pc.tint[1]=c[1];dr.pc.tint[2]=c[2];dr.pc.material[3]=2;}}}
        catch(...){release(next);throw;}
        d.graphicsQueue().waitIdle();release(ghosts);ghosts=std::move(next);ghostKey=k.str();
    }
    template<class Visit> void forEachDraw(Visit visit,bool casters=false){
        auto batch=[&](Batch&b){if(b.owner){if(b.owner==volumeTarget||hideModels)return;if(!std::any_of(placements.objects().begin(),placements.objects().end(),[&](auto&o){return o.id==b.owner;}))return;if(edited.contains(b.owner)&&&edited.at(b.owner)!=&b)return;}for(auto&draw:b.draws)if(draw.count)visit(draw);};
        batch(base);batch(floor);for(auto&[_,b]:resident)batch(b);for(auto&[_,b]:edited)batch(b);if(showLightMarkers&&!hideOverlays)batch(lightMarkers);if(!hideOverlays)batch(selectionLines);if(!hideOverlays&&!casters)batch(ghosts);
    }
    rme::FrameGraph::Resource cull(rme::FrameGraph&graph,const float*vp,float pixels){std::vector<rme::GpuDrawCandidate> candidates;forEachDraw([&](Draw&draw){auto candidate=draw.candidate;if(!lodEnabled)candidate.maximum[3]=1;candidates.push_back(candidate);});if(candidates.empty())return UINT32_MAX;culling.prepare(candidates);return culling.addPass(graph,vp,pixels);}
    void cullingReport(){if(!gpuDriven)return;auto args=culling.readArguments();uint64_t visible=0,indices=0;for(auto&a:args){visible+=a.instanceCount!=0;if(a.instanceCount)indices+=a.indexCount;}std::cout<<"[gpu-scene] draws="<<args.size()<<" visible="<<visible<<" triangles="<<indices/3<<std::endl;}
    // Floor colour (linear) replaces the scene file's when colored; an image replaces both.
    size_t floorCount()const{return floorBoxes.size();}
    void setFloor(bool colored,std::array<float,3> c,rme::TxdTexture image){floorColored=colored;floorColor={c[0],c[1],c[2],1};floorImage=std::move(image);buildFloor();}
    void renderSun(GraphicsCommandList&c){if(!sunEnabled)return;c.setPipeline(shadowPipeline);c.setConstants({reinterpret_cast<const std::byte*>(sun.matrix),64});forEachDraw([&](Draw&draw){c.setBindings(draw.shadowBinding);c.setVertexBuffer(draw.vertex,sizeof(rme::Vertex));c.setIndexBuffer(draw.index);c.drawIndexed(draw.count,1,draw.first);},true);}
    uint64_t volumeTarget=0;
    void prepare(GraphicsCommandList& c) {
        c.transition(lightBuffer,BufferState::UniformRead);c.transition(sunBuffer,BufferState::UniformRead);
        forEachDraw([&](Draw&draw){c.transition(draw.vertex,BufferState::Vertex);c.transition(draw.index,BufferState::Index);});
    }
    void render(GraphicsCommandList& c,const float* vp,rme::Vec3 eye) {
        c.setPipeline(litPipeline);
        uint64_t drawIndex=0;forEachDraw([&](Draw&draw){
            std::copy(vp,vp+16,draw.pc.mvp);draw.pc.eye[0]=eye.x;draw.pc.eye[1]=eye.y;draw.pc.eye[2]=eye.z;
            auto pc=draw.pc;if(forceToon&&pc.material[3]<.5f)pc.material[2]=1;c.setBindings(draw.binding);c.setConstants(bytes(pc));c.setVertexBuffer(draw.vertex,sizeof(rme::Vertex));
            c.setIndexBuffer(draw.index);if(gpuDriven)c.drawIndexedIndirect(culling.arguments(),drawIndex*sizeof(DrawIndexedArguments));else c.drawIndexed(draw.count,1,draw.first);++drawIndex;
        });
    }
};
LRESULT CALLBACK windowProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_CLOSE)
    {
        DestroyWindow(h);
        return 0;
    }
    if (m == WM_DESTROY)
    {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
int wmain(int argc, wchar_t **argv)
{
    bool projectLaunch=false,silentLaunch=false;for(int i=1;i<argc;++i){std::wstring value=argv[i];if(value==L"--hidden")silentLaunch=true;if(value.size()>=8&&(value.substr(value.size()-8)==L".rmeproj"||value.substr(value.size()-8)==L".raeproj"))projectLaunch=true;}
    try
    {
        wchar_t executableFile[32768]{};auto executableLength=GetModuleFileNameW(nullptr,executableFile,32768);if(!executableLength||executableLength>=32768)throw std::runtime_error("cannot locate runtime executable");
        auto executableRoot=std::filesystem::path(executableFile).parent_path();bool packaged=std::filesystem::is_regular_file(executableRoot/L"manifest.json")||std::filesystem::is_directory(executableRoot/L"content");
        if(packaged&&(!std::filesystem::is_directory(executableRoot/L"content")||!std::filesystem::is_directory(executableRoot/L"rhi_shaders")))throw std::runtime_error("incomplete runtime package: missing content or rhi_shaders");
        if(packaged)runtimeShaderDirectory=rme::editor::utf8(executableRoot/L"rhi_shaders");
        std::vector<std::wstring> launchStorage;std::vector<wchar_t*> launchPointers;
        launchStorage.emplace_back(argv[0]);for(auto&argument:rme::runtime::readLaunch(executableRoot/(std::filesystem::path(executableFile).stem().wstring()+L".rmerun")))launchStorage.push_back(std::filesystem::u8path(argument).wstring());
        for(int index=1;index<argc;++index)launchStorage.emplace_back(argv[index]);for(auto&argument:launchStorage)launchPointers.push_back(argument.data());argc=int(launchPointers.size());argv=launchPointers.data();
        bool runtimeMode=false;std::string networkScene;
        // AVG story played with the game: script file and whether Play runs it.
        std::string avgScript;bool avgEnabled=false;
        float jumpWanted=0,sinceGround=1;bool jumpBlocked=false;std::vector<std::pair<double,rme::Key>> pressTimes;size_t pressAt=0;double pressClock=0;double playJumpAt=-1,playClock=0;bool scriptedJumped=false;
        // Designed title / Esc menus (RME_UI text).
        std::string menuText;
        Backend backend = Backend::Vulkan;
        bool backendGiven = false;
        rme::stream::Options streamOptions;
        rme::time::Options clockOptions;
        rme::gui::Options guiOptions;
#ifdef RME_STUDIO
        guiOptions.enabled=true;guiOptions.integrated=true;
#endif
#ifdef RME_ANIME
        guiOptions.anime=true;rme::editor::EngineSettings::application(L"RollingAnime");
#endif
#ifdef RME_STUDIO
        projectLaunch=true;
#endif
        rme::net::Options networkOptions;
        rme::net::MoveInput scriptedInput;
        bool networkScripted = false, networkFreeCamera = false;
        struct RoutePoint{float x=0,z=0;bool jump=false;};std::vector<RoutePoint> route;size_t routeAt=0;double routeRest=0;
        bool playing=false,gpuDriven=true,lodEnabled=true,aoEnabled=true,sunEnabled=true;std::string characterAsset,saveGame,loadGame,gameAssembly;std::optional<rme::runtime::SessionState> resumed;rme::LocomotionClips characterClips;float playX=0,playZ=0;bool playScripted=false;
        auto previewOptions=rme::preview::Options{};
        rme::physics::tmamts::ElasticOptions elasticOptions;
#ifdef RME_HAS_PARTICLES
        rme::particles::Options sparksOptions;
        sparksOptions.config.origin = {2.0f, .05f, 2.5f};
#endif
        bool validation = false, hidden = false,discardOnClose=false,audioDevice=true;
        std::string startupProjectFile;
        rme::editor::EngineSettings settings;bool useSettings=false;
        uint32_t limit = 0;
        std::string maskCapture;
        std::string capture, scene = "scenes/mini.rmscene", live2d, mmdAsset, mmdMotion, materialFx;
        std::vector<std::string> mmeFiles, controlValues;
        std::string controller, controllerMotion, scriptAssembly, scriptSource;
        bool showScriptEditor = false;
        auto absoluteUtf8 = [](const std::string &value) {
            auto p = std::filesystem::absolute(std::filesystem::u8path(value)).u8string();
            return std::string(p.begin(), p.end());
        };
        bool defaultMmd = false;
        for (int i = 1; i < argc; ++i)
        {
            int length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, argv[i], -1, nullptr, 0, nullptr, nullptr);
            if (!length)
                throw std::runtime_error("invalid Unicode command line");
            std::string a(size_t(length), 0);
            WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, argv[i], -1, a.data(), length, nullptr, nullptr);
            a.pop_back();
            if(a.rfind("--capture-mask=",0)==0){maskCapture=absoluteUtf8(a.substr(15));continue;}
            if(a.rfind("--game-script=",0)==0){gameAssembly=absoluteUtf8(a.substr(14));continue;}
            if(a.rfind("--save-game=",0)==0){saveGame=absoluteUtf8(a.substr(12));continue;}
            if(a.rfind("--load-game=",0)==0){loadGame=absoluteUtf8(a.substr(12));continue;}
            // Scripted jump for automated checks: once, the given seconds after Play starts.
            if(a.rfind("--play-jump=",0)==0){playJumpAt=std::atof(a.substr(12).c_str());if(!(playJumpAt>=0&&playJumpAt<3600))throw std::invalid_argument("play-jump requires seconds in [0,3600)");continue;}
            // Taps of the jump / interact key for automated checks, each down for one rendered frame like
            // the shortest real press: seconds of play, "1,1.7,p4,..." (p: the pause key). Unlike --play-jump they take the
            // keyboard's path through the frame.
            if(a.rfind("--play-press=",0)==0){std::istringstream all(a.substr(13));std::string part;while(std::getline(all,part,',')){bool pause=!part.empty()&&part[0]=='p';double at=std::atof(part.c_str()+pause);if(!(at>=0&&at<3600)||(!pressTimes.empty()&&at<=pressTimes.back().first))throw std::invalid_argument("play-press requires increasing seconds in [0,3600)");pressTimes.push_back({at,pause?rme::Key::Pause:rme::Key::Interact});}continue;}
            if(a.rfind("--play-input=",0)==0){std::istringstream input(a.substr(13));char comma,extra;if(!(input>>playX>>comma>>playZ)||comma!=','||(input>>extra)||!std::isfinite(playX)||!std::isfinite(playZ)||std::abs(playX)>1||std::abs(playZ)>1)throw std::invalid_argument("play-input requires x,z in [-1,1]");playScripted=true;continue;}
            // Scripted route for automated checks: "x,z;x,z,j;..." runs from point to point (j jumps
            // on arriving). It starts over when a script moves the player, and at its end presses
            // Space every two seconds.
            if(a.rfind("--play-path=",0)==0){std::istringstream all(a.substr(12));std::string part;while(std::getline(all,part,';')){std::istringstream in(part);char comma,extra;RoutePoint p;if(!(in>>p.x>>comma>>p.z)||comma!=','||!std::isfinite(p.x)||!std::isfinite(p.z))throw std::invalid_argument("play-path requires x,z[,j];...");if(in>>comma){if(comma!=','||!(in>>extra)||extra!='j')throw std::invalid_argument("play-path requires x,z[,j];...");p.jump=true;}route.push_back(p);}if(route.empty())throw std::invalid_argument("play-path is empty");continue;}
            if(a=="--no-ao"){aoEnabled=false;continue;}
            if(a=="--no-shadows"){sunEnabled=false;continue;}
            if(a=="--cpu-draw"){gpuDriven=false;continue;}
            if(a=="--no-lod"){lodEnabled=false;continue;}
            if(a=="--runtime"){runtimeMode=true;continue;}
            if(a=="--gui")runtimeMode=false;
            if(a.rfind("--net-scene=",0)==0){networkScene=absoluteUtf8(a.substr(12));continue;}
            if(a=="--audio-offline"){audioDevice=false;continue;}
            if(a=="--play"){playing=true;continue;}
            if(a.rfind("--avg=",0)==0){avgScript=absoluteUtf8(a.substr(6));avgEnabled=true;continue;}
            if(a.rfind("--character=",0)==0){characterAsset=rme::editor::resolveModelPath(absoluteUtf8(a.substr(12)));continue;}
            if(guiOptions.parse(a))continue;
            if(clockOptions.parse(a))continue;
            if (streamOptions.parse(a)) continue;
            if (networkOptions.parse(a)) continue;
            if (a == "--net-free-camera") { networkFreeCamera = true; continue; }
            if (a.rfind("--net-input=", 0) == 0)
            {
                std::istringstream input(a.substr(12)); char comma, extra;
                if (!(input >> scriptedInput.x >> comma >> scriptedInput.z) || comma != ',' || (input >> extra)
                    || !std::isfinite(scriptedInput.x) || !std::isfinite(scriptedInput.z)
                    || std::abs(scriptedInput.x) > 1 || std::abs(scriptedInput.z) > 1)
                    throw std::invalid_argument("net-input must be x,z in [-1,1]");
                networkScripted = true; continue;
            }
            if(previewOptions.parse(a))continue;
            if(elasticOptions.parse(a)) continue;
#ifdef RME_HAS_PARTICLES
            if (sparksOptions.parse(a))
                continue;
#endif
            if (a == "--backend=d3d12" || a == "--backend=vulkan")
                backendGiven = true;
            if (a == "--backend=d3d12")
                backend = Backend::D3D12;
            else if (a == "--script-editor")
                showScriptEditor = true;
            else if (a.rfind("--script=", 0) == 0)
                scriptAssembly = absoluteUtf8(a.substr(9));
            else if (a.rfind("--script-source=", 0) == 0)
                scriptSource = absoluteUtf8(a.substr(16));
            else if (a == "--validation")
                validation = true;
            else if (a == "--hidden")
                hidden = true;
            else if (a.rfind("--frames=", 0) == 0)
                limit = std::stoul(a.substr(9));
            else if (a.rfind("--capture=", 0) == 0)
                capture = a.substr(10);
            else if (a.rfind("--scene=", 0) == 0)
                scene = a.substr(8);
#ifdef RME_HAS_LIVE2D
            else if (a == "--live2d")
                live2d = std::string(RME_CUBISM_RESOURCE_DIR) + "/Haru/Haru.model3.json";
            else if (a.rfind("--live2d=", 0) == 0)
                live2d = a.substr(9);
#endif
#ifdef RME_HAS_MMD
            else if (a.rfind("--controller=", 0) == 0)
                controller = absoluteUtf8(a.substr(13));
            else if (a.rfind("--controller-vmd=", 0) == 0)
                controllerMotion = absoluteUtf8(a.substr(17));
            else if (a.rfind("--control=", 0) == 0)
                controlValues.push_back(a.substr(10));
            else if (a == "--mme")
                mmeFiles.push_back(std::string(RME_MME_EFFECT_DIR) + "/cinematic/effect.rmefx");
            else if (a.rfind("--mme=", 0) == 0)
                mmeFiles.push_back(absoluteUtf8(a.substr(6)));
            else if (a == "--material-fx")
                materialFx = std::string(RME_MME_EFFECT_DIR) + "/rim_toon/effect.rmefx";
            else if (a.rfind("--material-fx=", 0) == 0)
                materialFx = absoluteUtf8(a.substr(14));
            else if (a == "--mmd")
            {
                mmdAsset = std::string(RME_MMD_ASSET_DIR) + "/Gene_light.pmx";
                defaultMmd = true;
            }
            else if (a.rfind("--mmd=", 0) == 0)
                mmdAsset = a.substr(6);
            else if (a.rfind("--vmd=", 0) == 0)
                mmdMotion = a.substr(6);
#endif
            else if(a=="--discard-on-close")discardOnClose=true;
            else if(rme::editor::projectFilename(a)){guiOptions.project=a;guiOptions.enabled=true;}
            else if (a != "--backend=vulkan")
                throw std::invalid_argument("unknown argument: " + a);
        }
#ifdef RME_STUDIO
        bool explicitScene=false;for(int i=1;i<argc;++i)if(std::wstring_view(argv[i]).starts_with(L"--scene="))explicitScene=true;
        // Engine settings (per user): last project, backend, window layout, enabled plugins.
        useSettings=!runtimeMode;
        if(useSettings){
            try{settings=rme::editor::EngineSettings::load();}catch(const std::exception&e){std::cerr<<"[settings] "<<e.what()<<std::endl;useSettings=false;}
            if(useSettings){
                if(!backendGiven&&settings.backend=="d3d12")backend=Backend::D3D12;
                guiOptions.layout={settings.window,settings.maximized,settings.panelsCollapsed,settings.panel,settings.collapsedGroups,settings.language=="en"?1:settings.language=="ja"?2:0};
                std::error_code missing;
                if(!explicitScene&&guiOptions.project.empty()&&!settings.lastProject.empty()&&std::filesystem::is_regular_file(std::filesystem::u8path(settings.lastProject),missing))
                    guiOptions.project=settings.lastProject;
                std::cout<<"[settings] file="<<rme::editor::EngineSettings::file()<<" plugins="<<settings.enabledPlugins.size()<<std::endl;
            }
        }
        if(!runtimeMode&&!explicitScene&&!rme::editor::projectFilename(guiOptions.project)){
            auto workspace=std::filesystem::u8path(guiOptions.project);
            if(workspace.empty()){wchar_t local[32768]{};auto count=GetEnvironmentVariableW(L"LOCALAPPDATA",local,32768);if(!count||count>=32768)throw std::runtime_error("cannot locate LOCALAPPDATA");workspace=std::filesystem::path(local)/
#ifdef RME_ANIME
                L"RollingAnime/DefaultProject";}
            auto file=workspace/L"Anime.raeproj";
            // Earlier RollingAnime builds named the default project Anime.rmeproj: copied once, the old file stays.
            if(auto old=workspace/L"Anime.rmeproj";!std::filesystem::exists(file)&&std::filesystem::exists(old))std::filesystem::copy_file(old,file);
#else
                L"RollingMesh/Studio/DefaultProject";}
            auto file=workspace/L"Studio.rmeproj";
#endif
            if(!std::filesystem::exists(file))rme::editor::createStudioProject(rme::editor::utf8(file),RME_SAMPLE_CHARACTER);
            guiOptions.project=rme::editor::utf8(file);
        }
#endif
#ifdef RME_HAS_MMD
        if(elasticOptions.enabled && mmdAsset.empty()) {
            mmdAsset=std::string(RME_MMD_ASSET_DIR)+"/Gene_light.pmx";
            defaultMmd=true;
        }
#else
        if(elasticOptions.enabled)throw std::runtime_error("this build has no MMD elastic adapter");
#endif
#ifdef RME_HAS_MONO
        if ((showScriptEditor || !scriptAssembly.empty() || !scriptSource.empty()) && mmdAsset.empty())
        {
            mmdAsset = std::string(RME_MMD_ASSET_DIR) + "/Gene_light.pmx";
            defaultMmd = true;
        }
#else
        if (showScriptEditor || !scriptAssembly.empty() || !scriptSource.empty())
            throw std::runtime_error("this build has no Mono SDK");
#endif
        if(!aoEnabled&&!maskCapture.empty())throw std::invalid_argument("capture-mask requires AO enabled");
        if(!loadGame.empty()){resumed=rme::runtime::loadSession(loadGame);scene=resumed->scene;characterAsset=resumed->character;playing=true;clockOptions.start=resumed->worldTime;if(!resumed->project.empty())guiOptions.project=resumed->project;}
        if(!guiOptions.project.empty())guiOptions.project=absoluteUtf8(guiOptions.project);
        if(rme::editor::projectFilename(guiOptions.project)){startupProjectFile=guiOptions.project;auto doc=rme::editor::readProject(startupProjectFile);guiOptions.project=doc.root;guiOptions.enabled=!runtimeMode;scene=doc.scene;if(characterAsset.empty())characterAsset=doc.character;if(gameAssembly.empty())gameAssembly=doc.gameplayAssembly;if(avgScript.empty()){avgScript=doc.avgScript;avgEnabled=doc.avgEnabled;}if(menuText.empty())menuText=doc.menuDesign;characterClips={doc.locomotionClips[0],doc.locomotionClips[1],doc.locomotionClips[2]};previewOptions.camera=doc.camera;clockOptions.start=doc.worldTime;clockOptions.scale=doc.timeScale;streamOptions=doc.streaming;}
        if(runtimeMode&&playing&&clockOptions.scale==0)clockOptions.scale=1;
        std::filesystem::current_path(packaged?executableRoot/L"content":std::filesystem::path(RME_SOURCE_DIR)/L"vulkan");
        if(packaged)std::cout<<"[runtime] content="<<rme::editor::utf8(std::filesystem::current_path())<<" shaders="<<runtimeShaderDirectory<<std::endl;
        // Editor windows lay themselves out for the monitor DPI; games keep their size.
        if(!runtimeMode)SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        WNDCLASSW wc{};
        wc.lpfnWndProc = windowProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(101));
        wc.lpszClassName = L"RME_Common_RHI";
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        RegisterClassW(&wc);
        RECT rect{0, 0, 1280, 720};
        AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);
        // A finished game: no editor menu, and its keys never reach an input method (Shift, Space and
        // WASD would open or switch it while playing).
        const bool gameWindow=runtimeMode&&playing;
        auto windowTitle=runtimeMode?std::filesystem::path(executableFile).stem().wstring():std::wstring(backend==Backend::D3D12?L"RME RHI — D3D12":L"RME RHI — Vulkan");
        auto hwnd =
            CreateWindowW(wc.lpszClassName, windowTitle.c_str(),
                          WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left,
                          rect.bottom - rect.top, nullptr, nullptr, wc.hInstance, nullptr);
        if (!hwnd)
            throw std::runtime_error("CreateWindow failed");
        if(gameWindow)ImmAssociateContext(hwnd,nullptr);
        rme::platform::setWindowIcon(hwnd);
        if(networkOptions.enabled&&!networkOptions.host&&clockOptions.overridden)throw std::invalid_argument("client world time is controlled by the server");
        if(playing&&networkOptions.enabled)throw std::invalid_argument("local play and network play are separate sessions");
        if(playing&&characterAsset.empty()){auto generated=std::filesystem::current_path()/L"assets"/L"robot.glb";auto fox=std::filesystem::path(RME_SOURCE_DIR)/L"vulkan"/L"assets"/L"Fox.glb";characterAsset=rme::editor::utf8((packaged||std::filesystem::exists(generated))?generated:std::filesystem::exists(fox)?fox:std::filesystem::path(RME_SAMPLE_CHARACTER));}
        previewOptions.validate();
        if (!hidden && !previewOptions.only)
            ShowWindow(hwnd, SW_SHOW);
        DeviceDesc dd{hwnd, 1280, 720, validation, true};
        auto d = backend == Backend::Vulkan ? createVulkanDevice(dd) : createD3D12Device(dd);
        std::cout << "[RHI] " << (backend == Backend::Vulkan ? "Vulkan" : "D3D12") << " / " << d->name() << '\n';
#ifdef RME_HAS_LIVE2D
        std::unique_ptr<rme::live2d::Model> liveModel;
        std::unique_ptr<rme::live2d::Renderer> liveRenderer;
        if (!live2d.empty())
        {
            liveModel = std::make_unique<rme::live2d::Model>(live2d);
            liveRenderer = std::make_unique<rme::live2d::Renderer>(*d, *liveModel, runtimeShaderDirectory);
        }
#endif
#ifdef RME_HAS_MMD
        auto controls = std::make_shared<rme::mmd::ControlObjects>();
        std::unique_ptr<rme::mmd::Model> controllerModel;
        if (!controller.empty())
        {
            controllerModel = std::make_unique<rme::mmd::Model>(controller);
            controls->bindModel(std::filesystem::u8path(controller).filename().string(), *controllerModel);
            if (!controllerMotion.empty())
                controllerModel->loadMotion(controllerMotion);
        }

        std::string mmdObjectName;
        std::unique_ptr<rme::mmd::Model> mmdModel;
        std::unique_ptr<rme::mmd::Renderer> mmdRenderer;
        std::vector<std::unique_ptr<rme::mmd::Effect>> effects;
        std::unique_ptr<rme::mmd::Effect> objectEffect;
        for (auto &file : mmeFiles)
            effects.push_back(std::make_unique<rme::mmd::Effect>(*d, file));
        if (!materialFx.empty())
            objectEffect = std::make_unique<rme::mmd::Effect>(*d, materialFx);

        if (!mmdAsset.empty())
        {
            mmdModel = std::make_unique<rme::mmd::Model>(mmdAsset);
            mmdObjectName = std::filesystem::u8path(mmdAsset).filename().string();
            controls->bindModel(mmdObjectName, *mmdModel);
            mmdModel->place({4.3f, 0, 4.f}, 2.4f);
            if (mmdMotion.empty() && defaultMmd)
                mmdMotion = std::string(RME_MMD_ASSET_DIR) + "/motion/01_happy.vmd";
            if (!mmdMotion.empty() && mmdMotion != "none")
                mmdModel->loadMotion(mmdMotion);
            if(elasticOptions.enabled) mmdModel->enableElastic(elasticOptions.config,elasticOptions.material);
            mmdRenderer = std::make_unique<rme::mmd::Renderer>(*d, *mmdModel, runtimeShaderDirectory,Format::RGBA16Float);
            if (objectEffect)
            {
                objectEffect->setControlObjects(controls, mmdObjectName);
                mmdRenderer->setEffect(objectEffect.get());
            }
            std::cout << "[MMD asset credit] CG-CA Gene (c) 2023 by Nagoya Institute of Technology, Moonshot R&D Goal "
                         "1 Avatar Symbiotic Society (default sample only)\n";
        }
#endif
#ifdef RME_HAS_MMD
        for (auto &item : controlValues)
        {
            auto a = item.find(':'), b = item.find(':', a == std::string::npos ? 0 : a + 1);
            if (a == std::string::npos || b == std::string::npos)
                throw std::invalid_argument("control syntax: object:item:value[,value]");
            std::vector<float> values;
            std::istringstream input(item.substr(b + 1));
            std::string term;
            while (std::getline(input, term, ','))
            {
                size_t used = 0;
                float v = std::stof(term, &used);
                if (used != term.size())
                    throw std::invalid_argument("invalid control number");
                values.push_back(v);
            }
            controls->setValue(item.substr(0, a), item.substr(a + 1, b - a - 1), values);
        }
#endif
#ifdef RME_HAS_MONO
        auto scriptEditor =
            std::make_unique<rme::script::ScriptEditor>(hwnd, mmdModel.get(), showScriptEditor && !hidden, !gameWindow);
        if (!scriptSource.empty())
            scriptEditor->open(scriptSource);
        if (!scriptAssembly.empty())
            scriptEditor->loadAssembly(scriptAssembly);
#endif
        Scene world(*d,sunEnabled);world.gpuDriven=gpuDriven;world.lodEnabled=lodEnabled;
        if(startupProjectFile.empty())world.load(scene,streamOptions,guiOptions.enabled||playing||!gameAssembly.empty());else world.loadBackground(scene);
        std::unique_ptr<rme::net::Server> networkServer;
        std::unique_ptr<rme::net::Client> networkClient;
        std::unique_ptr<rme::net::View> networkView;
        if (networkOptions.enabled)
        {
            auto networkWorld = rme::net::loadWorld(networkScene.empty()?scene:networkScene);
            auto endpoint = networkOptions.address;
            if (networkOptions.host)
            {
                networkServer = std::make_unique<rme::net::Server>(endpoint, networkWorld,rme::net::maxPlayers,clockOptions);
                endpoint.port = networkServer->port();
                std::cout << "[net-host] listen=" << endpoint.host << ':' << endpoint.port << std::endl;
                // The local client connects through loopback even when the host listens on all interfaces.
                if (endpoint.host == "0.0.0.0") endpoint.host = "127.0.0.1";
            }
            networkClient = std::make_unique<rme::net::Client>(networkWorld.hash());
            networkClient->connect(endpoint);
            networkView = std::make_unique<rme::net::View>(*d, world.pipeline, world.white);
            std::cout << "[net] connecting " << endpoint.host << ':' << endpoint.port << std::endl;
        }
        else if (networkScripted) throw std::invalid_argument("net-input requires host/connect");
#ifdef RME_HAS_PARTICLES
        std::unique_ptr<rme::particles::Sparks> sparks;
        if (sparksOptions.enabled)
            sparks = std::make_unique<rme::particles::Sparks>(*d, sparksOptions.config, runtimeShaderDirectory,
                                                              Format::RGBA16Float, world.colliders);
#ifdef RME_HAS_MMD
        if (sparks && mmdModel && sparksOptions.config.meshCollision)
            sparks->setCollisionMesh(mmdModel->vertices(), mmdModel->indices());
#endif
#endif
        auto post = [&](const char *shaderName, Format color) {
            PipelineDesc pd;
            pd.vertex = shader(shaderName, "vs", backend);
            pd.pixel = shader(shaderName, "ps", backend);
            pd.colors = {color};
            if(std::string(shaderName)=="spectrum")pd.constants=80;
            pd.depthWrite = pd.depthTest = false;
            pd.bindings = {{0, BindingType::Texture}, {8, BindingType::Sampler, {Filter::Linear, Address::Clamp}}};
            return d->createPipeline(pd);
        };
        PipelineDesc overlayDesc;overlayDesc.vertex=shader("editor_overlay","vs",backend);overlayDesc.pixel=shader("editor_overlay","ps",backend);overlayDesc.colors={Format::RGBA8};overlayDesc.depthWrite=overlayDesc.depthTest=false;overlayDesc.constants=16;auto selectionOverlay=d->createPipeline(overlayDesc);
        auto tonePipeline = post("tonemap", Format::RGBA8), presentPipeline = post("fullscreen", d->backbufferFormat());
        PipelineDesc backdropDesc;backdropDesc.vertex=shader("backdrop","vs",backend);backdropDesc.pixel=shader("backdrop","ps",backend);backdropDesc.colors={Format::RGBA16Float};backdropDesc.depth=Format::Depth32;
        backdropDesc.depthWrite=backdropDesc.depthTest=false;backdropDesc.constants=16;backdropDesc.bindings={{0,BindingType::Texture},{8,BindingType::Sampler,{Filter::Linear,Address::Clamp}}};auto backdropPipeline=d->createPipeline(backdropDesc);
        auto spectrumPipeline=post("spectrum",Format::RGBA8);
        // AVG layer: blended over the finished frame, redrawn only when the story view changes.
        PipelineDesc avgDesc;avgDesc.vertex=shader("avg","vs",backend);avgDesc.pixel=shader("avg","ps",backend);avgDesc.colors={Format::RGBA8};avgDesc.depthWrite=avgDesc.depthTest=false;avgDesc.blend=true;
        avgDesc.bindings={{0,BindingType::Texture},{8,BindingType::Sampler,{Filter::Linear,Address::Clamp}}};auto avgPipeline=d->createPipeline(avgDesc);
        // 赛璐璐吃撮影: the same image, blended into the scene's HDR colour before the 撮影 pass.
        PipelineDesc celDesc=avgDesc;celDesc.pixel=shader("cel_hdr","ps",backend);celDesc.colors={Format::RGBA16Float};
        auto celHdrPipeline=d->createPipeline(celDesc);
        // 赛璐璐挡住 3D: depth only, so the opaque paint hides the scene from the AO and ink lines.
        PipelineDesc celDepthDesc=avgDesc;celDepthDesc.pixel=shader("cel_depth","ps",backend);celDepthDesc.colors.clear();
        celDepthDesc.depth=Format::Depth32;celDepthDesc.depthWrite=celDepthDesc.depthTest=true;celDepthDesc.blend=false;
        auto celDepthPipeline=d->createPipeline(celDepthDesc);
        std::unique_ptr<rme::avg::Runner> story;rme::avg::Canvas avgCanvas;Texture avgTexture{};BindingGroup avgGroup{};
        uint64_t avgDrawn=0;uint32_t avgW=0,avgH=0;int avgHover=-1,avgDrawnHover=-2;std::vector<std::array<int,4>> avgChoices;
        // Menus: 0 none, 1 title screen, 2 Esc menu. menuPreview shows a screen in the editor (2D mode).
        rme::avg::MenuDesign menus;int menuMode=0,menuPreview=-1;uint64_t menuRevision=1,layerKey=0;
        auto setMenus=[&](const std::string&text){menus=text.empty()?rme::avg::MenuDesign{}:rme::avg::MenuDesign::parse(text,"");menuText=text;++menuRevision;};
        rme::rs::State spectrumState;
        rme::rs::Medium mediumState;std::unique_ptr<rme::rs::Volume> volumeRenderer;
        rme::editor::Scenery scenery; // project's background (colour or image) and floor
        Texture backdrop{};BindingGroup backdropGroup{};float backdropAspect=1;std::string backdropPath; // background image, when set
        std::vector<rme::Vertex> volumeVertices;std::vector<uint32_t> volumeIndices;uint64_t volumeTarget=0,volumeRevision=0;
        Texture mediumTexture{};
        Texture spectrumTexture{};BindingGroup spectrumGroup{};Texture spectrumSource{};
        Texture hdr{}, depth{}, ldr{}, shownTexture{}, sampledTexture{};
        float effectTime = 0;
        BindingGroup toneGroup{}, presentGroup{};
        uint32_t width = 0, height = 0, frame = 0, swapWidth = 0, swapHeight = 0;
        rme::preview::OrbitCamera orbit(previewOptions.camera);
        auto preview=std::make_unique<rme::preview::Window>(*d,hwnd,orbit,previewOptions,runtimeShaderDirectory,hidden);
        preview->setGameplayControls(networkOptions.enabled);
        auto scenePost=std::make_unique<rme::ScenePostProcess>(*d,runtimeShaderDirectory);
        auto targets = [&](uint32_t w, uint32_t h) {
            if (hdr)
            {

                d->graphicsQueue().waitIdle();
                if(spectrumGroup)d->destroy(spectrumGroup);spectrumGroup={};spectrumSource={};
                if(volumeRenderer)volumeRenderer->discardBindings();
                d->destroy(mediumTexture);mediumTexture={};
                d->destroy(spectrumTexture);spectrumTexture={};
                d->destroy(toneGroup);
                d->destroy(presentGroup);
                d->destroy(hdr);
                d->destroy(depth);
                d->destroy(ldr);
            }
            width = w;
            height = h;
            hdr = d->createTexture(
                {w, h, 1, 1, Format::RGBA16Float, TextureUsage::Color | TextureUsage::Sampled, "scene HDR"});
            depth = d->createTexture({w, h, 1, 1, Format::Depth32, TextureUsage::Depth|TextureUsage::Sampled, "scene depth"});
            ldr = d->createTexture({w, h, 1, 1, Format::RGBA8,
                                    TextureUsage::Color | TextureUsage::Sampled | TextureUsage::CopySource,
                                    "tonemapped"});
            mediumTexture=d->createTexture({w,h,1,1,Format::RGBA8,TextureUsage::Color|TextureUsage::Sampled|TextureUsage::CopySource,"optical volume output"});
            spectrumTexture=d->createTexture({w,h,1,1,Format::RGBA8,TextureUsage::Color|TextureUsage::Sampled|TextureUsage::CopySource,"RS graded output"});
            scenePost->resize(w,h,hdr,depth);
            Binding b{0, aoEnabled?scenePost->output():hdr};
            toneGroup = d->createBindings(tonePipeline, std::span(&b, 1));
            b.texture = ldr;
            presentGroup = d->createBindings(presentPipeline, std::span(&b, 1));
            sampledTexture = ldr;
        };
        targets(1280, 720);
        std::unique_ptr<rme::AudioSystem> runtimeAudio;
        auto audio=[&]()->rme::AudioSystem&{if(!runtimeAudio){auto candidate=std::make_unique<rme::AudioSystem>();if(!candidate->initialize(audioDevice))throw std::runtime_error("音频设备不可用");candidate->setListener({orbit.eye(),orbit.state().target-orbit.eye()});runtimeAudio=std::move(candidate);}return *runtimeAudio;};
        std::unique_ptr<PlayCharacter> character;
        rme::SceneDocument gameplayScene;if(!rme::readSceneDocument(scene,gameplayScene))throw std::runtime_error("cannot read gameplay scene");
        rme::Vec3 characterPosition{gameplayScene.spawn.x,gameplayScene.floorY+.03f,gameplayScene.spawn.y},locomotionVelocity{};float characterYaw=0;
        if(resumed){characterPosition=resumed->player;characterYaw=resumed->yaw;}
        if(!characterAsset.empty()&&!networkOptions.enabled){character=std::make_unique<PlayCharacter>(*d,characterAsset,runtimeShaderDirectory,characterClips);character->setLodEnabled(lodEnabled);}
        // 三渲二演员: every `actor` in the scene is a skinned glTF figure the timeline poses.
        // They stand on the floor, take the toon shading, the ink lines and 撮影 like the rest
        // of the picture, and hold their pose until a key says otherwise.
        struct SceneActor{std::unique_ptr<rme::SkinnedRenderer> skin;std::string name,asset;rme::Vec3 home{};float yaw=0;};
        std::vector<SceneActor> actors;
        auto buildActors=[&](const rme::SceneDocument&source){
            actors.clear();
            for(auto&item:source.items){
                if(item.type!=rme::SceneItemType::Actor)continue;
                SceneActor a;a.asset=item.asset;a.name=rme::editor::utf8(std::filesystem::u8path(item.asset).stem());
                a.home={item.position.x,source.floorY,item.position.z};a.yaw=item.yawDegrees;
                try{
                    a.skin=std::make_unique<rme::SkinnedRenderer>(*d,item.asset,runtimeShaderDirectory);
                    a.skin->setScale(std::max(.01f,item.fit)/1.8f);
                    a.skin->place(a.home,a.yaw*3.14159265f/180.f,0,0);
                }catch(const std::exception&e){std::cerr<<"[actor] "<<item.asset<<": "<<e.what()<<std::endl;continue;}
                std::cout<<"[actor] "<<actors.size()<<' '<<a.name<<" clips="<<a.skin->model().animCount<<" joints="<<a.skin->model().numJoints<<std::endl;
                actors.push_back(std::move(a));
            }
        };
        if(!networkOptions.enabled)buildActors(gameplayScene);
#ifdef RME_HAS_PHYSICS
        std::unique_ptr<rme::physics::World> physics;
        auto makePlayPhysics=[&](const rme::SceneDocument&source,rme::Vec3 feet){auto candidate=std::make_unique<rme::physics::World>();uint64_t id=1;bool floor=false;
            for(auto&item:source.items)if(item.type==rme::SceneItemType::Box&&(item.solid||item.position.y+item.halfExtent.y<=source.floorY+.01f)){candidate->addBox({id++,item.position,item.halfExtent});floor=floor||!item.solid;}
            if(!floor)candidate->addBox({id,{0,source.floorY-.5f,0},{1000,.5f,1000}});
            rme::physics::CharacterDesc desc;desc.id=UINT64_MAX;desc.feet=feet;candidate->addCharacter(desc);return candidate;};
        if(playing){physics=makePlayPhysics(gameplayScene,characterPosition);preview->setGameplayControls(true);}
#else
        if(playing)throw std::runtime_error("play mode requires the Bullet physics build");
#endif
        bool quit = false;
        rme::time::MonotonicTimer monotonic;
        rme::time::WorldClock worldClock(clockOptions.start,clockOptions.scale);
        rme::time::Frame worldFrame;
        auto networkState = rme::net::Connection::Connecting;
        double networkReport = 0;
        std::vector<rme::net::PlayerState> networkPlayers;
        auto gui=std::make_unique<rme::gui::Window>(hwnd,guiOptions,hidden);
        // Puts the project's background and floor on screen; returns what could not be read.
        auto applyScenery=[&]{
            std::string failed;gui->scenery(scenery);
            if(backdropPath!=scenery.backgroundImage){
                d->graphicsQueue().waitIdle();if(backdrop){d->destroy(backdropGroup);d->destroy(backdrop);backdrop={};backdropGroup={};}backdropPath=scenery.backgroundImage;
                if(!backdropPath.empty())try{auto t=rme::editor::loadTexture(backdropPath);backdrop=d->createTexture({uint32_t(t.width),uint32_t(t.height),1,1,Format::RGBA8,TextureUsage::Sampled,"background image"},bytes(t.rgba));
                    Binding b{0,backdrop};backdropGroup=d->createBindings(backdropPipeline,std::span(&b,1));backdropAspect=float(t.width)/float(std::max(t.height,1));}
                catch(const std::exception&e){failed="背景图片无法读取："+std::string(e.what());}
            }
            rme::TxdTexture floorImage;
            if(!scenery.floorImage.empty())try{floorImage=rme::editor::loadTexture(scenery.floorImage);}catch(const std::exception&e){failed="地板图片无法读取："+std::string(e.what());}
            std::array<float,3> linear;for(size_t k=0;k<3;++k)linear[k]=std::pow(scenery.floorColor[k],2.2f);
            world.setFloor(scenery.floorColored,linear,std::move(floorImage));
            if(!failed.empty())std::cerr<<"[scenery] "<<failed<<std::endl;
            return failed;
        };
        // 2.5D sprite stacking: settings saved with the project; slices baked when first drawn.
        rme::stack::Options stackOptions;std::unique_ptr<rme::stack::Renderer> stacks;std::set<std::string> failedStacks;
        std::optional<float> sideLane; // depth the character keeps while side-scrolling
        // Music and sound effects of the project; music runs while playing.
        rme::editor::ProjectAudio projectAudio;bool musicRunning=false;float stepTravel=0;
        auto playEffect=[&](const std::string&file,rme::Vec3 at,const char*what){
            if(file.empty())return;
            try{rme::SpatialSound s;s.position=at;s.volume=projectAudio.effectsVolume;if(audio().playSpatialFile(file,s))std::cout<<"[sound] effect="<<what<<std::endl;}
            catch(const std::exception&e){std::cerr<<"[sound] "<<what<<": "<<e.what()<<std::endl;}
        };
        auto viewCamera=[&](float aspect){
            auto s=orbit.state();
            // Screen up is the horizontal view direction, which stays defined looking straight down (90 degrees).
            if(stackOptions.enabled)return rme::Camera::orthographic(orbit.eye(),s.target,{-std::sin(orbit.yaw()),0,-std::cos(orbit.yaw())},2*s.distance*std::tan(s.fov*.5f),aspect,-1000,1500);
            return rme::Camera(orbit.eye(),s.target,{0,1,0},s.fov,aspect,.05f,1500);
        };
        std::unique_ptr<rme::editor::Project> editorProject;
        uint64_t mmdObjectId=0,emitterObjectId=0,placementRevision=UINT64_MAX;
        rme::Vec3 dragOffset{};
        bool placeMode=false;float placementPlane=0,placementSnap=0;
        std::function<void(const std::string&,rme::editor::Placement)> loadPrefab;
        auto boundsOf=[](const std::vector<rme::Vertex>&vertices){rme::AABB b{{INFINITY,INFINITY,INFINITY},{-INFINITY,-INFINITY,-INFINITY}};for(auto&v:vertices){auto p=v.position;b.mn={std::min(b.mn.x,p.x),std::min(b.mn.y,p.y),std::min(b.mn.z,p.z)};b.mx={std::max(b.mx.x,p.x),std::max(b.mx.y,p.y),std::max(b.mx.z,p.z)};}return b;};
        rme::editor::Clip motionClip;
        double motionTime=0;bool motionPlaying=true;
        std::string editorModelName=mmdAsset,pluginState="未启用外部插件";
        std::string activePlugin,activeMotion=mmdMotion=="none"?"":mmdMotion,activePose;
        std::map<unsigned,std::optional<std::array<float,4>>> priorBoneRotations;
#ifdef RME_HAS_MONO
        std::unique_ptr<rme::script::ScriptSession> scriptPlugin;
#endif
        auto project=[&]() -> rme::editor::Project& {
            if(!editorProject)editorProject=std::make_unique<rme::editor::Project>(guiOptions.project.empty()?rme::editor::utf8(packaged?executableRoot/L"out"/L"editor_project":std::filesystem::path(RME_SOURCE_DIR)/L"out"/L"editor_project"):guiOptions.project);
            return *editorProject;
        };
        // Built-in modules, then plugins installed for every project (engine folder), then this project's own.
        auto pluginKey=[](const rme::editor::Plugin&p){return p.manifest.empty()?"builtin:"+p.kind:p.manifest;};
        auto allPlugins=[&]{
            auto list=project().plugins();
            if(useSettings)try{auto engine=rme::editor::readPlugins(rme::editor::EngineSettings::pluginFolder(),true);list.insert(list.begin()+2,engine.begin(),engine.end());}catch(const std::exception&e){std::cerr<<"[settings] plugins: "<<e.what()<<std::endl;}
            for(auto&p:list)p.enabled=!p.manifest.empty()&&settings.enabledPlugins.contains(pluginKey(p));
            return list;
        };
        auto saveSettings=[&]{if(!useSettings)return;try{settings.save();}catch(const std::exception&e){std::cerr<<"[settings] "<<e.what()<<std::endl;}};
        std::vector<rme::gui::Action> injectedActions;
        bool controllerLoaded=false;   // the last loadEditorAsset took an MMD controller model
        auto refreshEditor=[&]() {
            rme::gui::Content content;auto& p=project();content.root=p.root();content.assets=p.assets();content.files=p.files();content.plugins=allPlugins();content.keys=motionClip.keys;content.objects=world.placements.objects();content.selection=world.placements.selected();if(!content.selection.empty())content.selectionTransform=world.placements.selectionPlacement();placementRevision=world.placements.revision();
#ifdef RME_HAS_MMD
            if(mmdModel)content.bones=mmdModel->boneNames();
#endif
            gui->content(content);
        };
#ifdef RME_HAS_MMD
        if(mmdModel){rme::editor::Object o;o.kind="mmd";o.source=mmdAsset;o.name=mmdObjectName;o.motion=mmdMotion=="none"?"":mmdMotion;o.placement.position={4.3f,0,4.f};o.localBounds=boundsOf(mmdModel->vertices());o.localBounds.mn=o.localBounds.mn-o.placement.position;o.localBounds.mx=o.localBounds.mx-o.placement.position;mmdObjectId=world.placements.add(o);}
#endif
#ifdef RME_HAS_PARTICLES
        if(sparks){rme::editor::Object o;o.kind="particles";o.name="GPU Sparks";o.localBounds={{-.2f,0,-.2f},{.2f,.5f,.2f}};o.placement.position=sparksOptions.config.origin;o.emitter={float(sparksOptions.config.rate),sparksOptions.config.gravity,sparksOptions.config.bounce,sparksOptions.config.smoke?1.f:0.f};emitterObjectId=world.placements.add(o);}
#endif
        if(guiOptions.enabled){if(startupProjectFile.empty())for(auto&o:world.placements.objects())if(o.kind!="particles"&&std::filesystem::is_regular_file(std::filesystem::u8path(o.source)))try{project().import(o.source);}catch(const std::exception&e){std::cerr<<"[asset-catalog] "<<e.what()<<std::endl;}refreshEditor();}
        auto restoreBones=[&](){
#ifdef RME_HAS_MMD
            if(mmdModel)for(auto&[bone,old]:priorBoneRotations){if(old)mmdModel->setBoneRotation(bone,*old);else mmdModel->clearBoneRotation(bone);}
#endif
            priorBoneRotations.clear();
        };
        // One bone turned to a local rotation in degrees, the way both the 动作 panel's keys and
        // the timeline's 骨骼 tracks give it. The bone it replaces is remembered for restoreBones.
        auto setBoneEuler=[&](unsigned bone,std::array<float,3> euler){
#ifdef RME_HAS_MMD
            if(!mmdModel)return;
            if(bone>=mmdModel->statistics().bones)throw std::invalid_argument("动作骨骼编号超出模型范围");
            if(!priorBoneRotations.contains(bone))priorBoneRotations[bone]=mmdModel->boneRotationOverride(bone);
            float x=euler[0]*3.14159265f/360,y=euler[1]*3.14159265f/360,z=euler[2]*3.14159265f/360;
            float sx=std::sin(x),cx=std::cos(x),sy=std::sin(y),cy=std::cos(y),sz=std::sin(z),cz=std::cos(z);
            mmdModel->setBoneRotation(bone,{sx*cy*cz-cx*sy*sz,cx*sy*cz+sx*cy*sz,cx*cy*sz-sx*sy*cz,cx*cy*cz+sx*sy*sz});
#else
            (void)bone;(void)euler;
#endif
        };
        auto applyClip=[&](){
#ifdef RME_HAS_MMD
            if(!mmdModel)return;
            for(auto& k:motionClip.sample(motionTime))setBoneEuler(k.bone,k.euler);
#endif
        };
        auto loadEditorMotion=[&](const std::string&path){
#ifdef RME_HAS_MMD
            if(!mmdModel)throw std::runtime_error("请先导入 PMX/PMD 动画模型");
            auto ext=lower(rme::editor::utf8(std::filesystem::u8path(path).extension()));
            if(ext==".rmeanim") {
                auto clip=rme::editor::readClip(path);for(auto& k:clip.keys)if(k.bone>=mmdModel->statistics().bones)throw std::invalid_argument("动作包含不存在的骨骼");
                restoreBones();motionClip=std::move(clip);motionTime=0;applyClip();mmdModel->seek(0);
            } else if(ext==".vmd") {mmdModel->loadMotion(path);restoreBones();motionClip={};motionClip.duration=std::max(.01f,mmdModel->duration());motionTime=0;}
            else if(ext==".vpd") {mmdModel->loadPose(path);restoreBones();motionTime=mmdModel->time();}
            else throw std::invalid_argument("动作格式需要 VMD / VPD / RMEANIM");
            if(ext==".vmd"){activeMotion=path;activePose.clear();}else if(ext==".vpd")activePose=path;
            if(mmdObjectId){auto o=world.placements.object(mmdObjectId);if(ext!=".rmeanim")o.motion=path;world.placements.replace(o.id,std::move(o));}
            project().import(path);refreshEditor();std::cout<<"[editor-motion] loaded="<<path<<std::endl;
#else
            throw std::runtime_error("此构建未启用 MMD");
#endif
        };
#ifdef RME_HAS_MONO
        struct Importer{std::string name,entry;std::unique_ptr<rme::script::MonoHost> host;std::vector<std::string> extensions;};
        std::vector<Importer> importers;
#endif
        std::string editMessage;
        auto loadEditorAsset=[&](const std::string&original){
#ifdef RME_HAS_MONO
            {
                auto path=rme::editor::utf8(std::filesystem::absolute(std::filesystem::u8path(original)).lexically_normal());auto ext=lower(rme::editor::utf8(std::filesystem::u8path(path).extension()));
                for(auto&importer:importers)if(std::find(importer.extensions.begin(),importer.extensions.end(),ext)!=importer.extensions.end()){
                    auto folder=std::filesystem::u8path(project().root())/L"Assets"/L"Imported"/std::filesystem::u8path(path).stem();
                    auto meshes=importer.host->import(path,rme::editor::utf8(folder/L"files"));
                    if(auto log=importer.host->takeLog();!log.empty())std::cout<<"[plugin-log] "<<log<<std::flush;
                    std::vector<rme::editor::Object> objects;for(size_t i=0;i<meshes.size();++i)objects.push_back(rme::editor::meshObject(meshes[i].name,meshes[i].positions,meshes[i].triangles,meshes[i].color,rme::editor::utf8(folder/("mesh_"+std::to_string(i+1)+".obj")),meshes[i].normals,meshes[i].uvs,meshes[i].texture));
                    if(objects.empty())throw std::runtime_error(importer.name+" 没有产生任何网格");
                    auto before=world.placements;std::vector<uint64_t> ids;
                    try{for(auto&o:objects)ids.push_back(world.placements.add(o));world.syncPlacements();}catch(...){world.placements=std::move(before);world.syncPlacements();throw;}
                    world.placements.select(ids);project().import(path);refreshEditor();
                    size_t triangles=0;for(auto&m:meshes)triangles+=m.triangles.size()/3;
                    editMessage=importer.name+"：导入 "+std::to_string(ids.size())+" 个网格，"+std::to_string(triangles)+" 个三角形";
                    std::cout<<"[plugin-import] plugin="<<importer.name<<" meshes="<<ids.size()<<" triangles="<<triangles<<std::endl;
                    return;
                }
            }
#endif
            auto incoming=rme::editor::resolveModelPath(original);
            if(incoming!=original)editMessage="已识别为 GIMI 模组："+rme::editor::utf8(std::filesystem::u8path(incoming).filename());
            const auto path=rme::editor::utf8(std::filesystem::absolute(std::filesystem::u8path(incoming)).lexically_normal());
            auto ext=lower(rme::editor::utf8(std::filesystem::u8path(path).extension()));
            if(ext==".wav"||ext==".flac"||ext==".mp3"){rme::SpatialSound settings;settings.position=world.placements.selected().empty()?rme::Vec3{0,1,0}:world.placements.pivot();if(!audio().playSpatialFile(path,settings))throw std::runtime_error("无法播放音频资源");std::cout<<"[editor-audio] preview="<<path<<std::endl;}
            else if(ext==".rmeprefab"){loadPrefab(path,{});return;}
            else if(ext==".mtl"||ext==".rmemat"){auto m=rme::editor::readMaterial(path);gui->material(m);std::cout<<"[editor-material] imported="<<path<<std::endl;}
            else if(ext==".vmd"||ext==".vpd"||ext==".rmeanim"){loadEditorMotion(path);return;}
            else if(ext==".pmx"||ext==".pmd") {
#ifdef RME_HAS_MMD
                auto model=std::make_unique<rme::mmd::Model>(path);
                // A controller model (e.g. ray-mmd's ray_controller.pmx) has no visible material:
                // its morphs are sliders for effects. It joins the effect controls and leaves the
                // current character alone instead of replacing it with an invisible one.
                if(std::none_of(model->materials().begin(),model->materials().end(),[](auto&m){return m.diffuse[3]>0;})){
                    auto name=rme::editor::utf8(std::filesystem::u8path(path).filename());controller=path;controllerModel=std::move(model);controllerLoaded=true;
                    controls->bindModel(name,*controllerModel);if(objectEffect)objectEffect->setControlObjects(controls,mmdObjectName);
                    auto morphs=controllerModel->morphNames();std::string sample;for(size_t i=0;i<morphs.size()&&i<6;++i)sample+=(i?"、":"")+morphs[i];
                    editMessage=name+" 是控制器模型：没有可见网格（材质全部透明），在 MMD 里也不显示。已作为效果控制器载入（"+std::to_string(morphs.size())+" 个控制项"+(sample.empty()?"":"："+sample+(morphs.size()>6?"…":""))+"），用于调节 ray-mmd 等效果；当前人物保持不变。";
                    std::cout<<"[editor-mmd] controller="<<path<<" morphs="<<morphs.size()<<std::endl;project().import(path);refreshEditor();return;
                }
                model->place({0,0,0},2.4f);
                auto renderer=std::make_unique<rme::mmd::Renderer>(*d,*model,runtimeShaderDirectory,Format::RGBA16Float);
                d->graphicsQueue().waitIdle();
#ifdef RME_HAS_MONO
                scriptPlugin.reset();scriptEditor.reset();activePlugin.clear();pluginState="模型已更换；脚本插件已停止";
#endif
                restoreBones();mmdRenderer.reset();mmdModel=std::move(model);mmdRenderer=std::move(renderer);
                controls=std::make_shared<rme::mmd::ControlObjects>();mmdObjectName=rme::editor::utf8(std::filesystem::u8path(path).filename());controls->bindModel(mmdObjectName,*mmdModel);
                if(controllerModel)controls->bindModel(rme::editor::utf8(std::filesystem::u8path(controller).filename()),*controllerModel);
                if(objectEffect){objectEffect->setControlObjects(controls,mmdObjectName);mmdRenderer->setEffect(objectEffect.get());}
                motionClip={};motionTime=0;motionPlaying=true;editorModelName=path;activeMotion.clear();activePose.clear();
                if(mmdObjectId)world.placements.remove(mmdObjectId);
                rme::editor::Object object;object.name=mmdObjectName;object.kind="mmd";object.source=path;object.localBounds=boundsOf(mmdModel->vertices());mmdObjectId=world.placements.add(object);world.placements.select(std::span(&mmdObjectId,1));
#ifdef RME_HAS_MONO
                scriptEditor=std::make_unique<rme::script::ScriptEditor>(hwnd,mmdModel.get(),false,!gameWindow);
#endif
#ifdef RME_HAS_PARTICLES
                if(sparks&&sparksOptions.config.meshCollision)sparks->setCollisionMesh(mmdModel->vertices(),mmdModel->indices());
#endif
                orbit.follow({0,1,0});
#else
                throw std::runtime_error("此构建未启用 MMD");
#endif
            }
            else if(ext==".png"||ext==".jpg"||ext==".jpeg"||ext==".dds"){auto image=rme::editor::loadTexture(path);std::cout<<"[editor-texture] "<<image.width<<'x'<<image.height<<std::endl;}
            else if(ext==".cs"||ext==".rmeplugin") { /* Register only; execution requires explicit plugin enable. */ }
            else if(ext==".unity"||ext==".prefab"){
                // Baked meshes go under the project so it stays self-contained.
                auto name=std::filesystem::u8path(path).stem();
                auto folder=std::filesystem::u8path(project().root())/L"Assets"/L"Unity"/name;
                auto imported=rme::editor::importUnityScene(path,rme::editor::utf8(folder));
                auto before=world.placements;std::vector<uint64_t> ids;
                try{for(auto&o:imported.objects)ids.push_back(world.placements.add(o));world.syncPlacements();}catch(...){world.placements=std::move(before);world.syncPlacements();throw;}
                world.placements.select(ids);
                for(auto&n:imported.notes)std::cout<<"[unity] note: "<<n<<std::endl;
                std::string summary="已导入 Unity 场景："+std::to_string(ids.size())+" 个物体，"+std::to_string(imported.meshFiles)+" 个网格";
                if(!imported.notes.empty()){summary+="；"+std::to_string(imported.notes.size())+" 条说明：";for(size_t i=0;i<imported.notes.size()&&i<8;++i)summary+="\n· "+imported.notes[i];}
                editMessage=summary;std::cout<<"[unity] objects="<<ids.size()<<" meshes="<<imported.meshFiles<<" notes="<<imported.notes.size()<<std::endl;
            }
            else {world.importModel(path);orbit.follow({0,1,0});std::cout<<"[editor-model] loaded="<<path<<std::endl;}
            project().import(path);refreshEditor();
        };
        auto rebuildSparks=[&](){
#ifdef RME_HAS_PARTICLES
            sparksOptions.config.validate();std::unique_ptr<rme::particles::Sparks> candidate;
            if(sparksOptions.enabled){candidate=std::make_unique<rme::particles::Sparks>(*d,sparksOptions.config,runtimeShaderDirectory,Format::RGBA16Float,world.colliders);
#ifdef RME_HAS_MMD
                if(mmdModel&&sparksOptions.config.meshCollision)candidate->setCollisionMesh(mmdModel->vertices(),mmdModel->indices());
#endif
            }
            d->graphicsQueue().waitIdle();sparks=std::move(candidate);
            if(sparks){rme::editor::Object object;if(emitterObjectId)object=world.placements.object(emitterObjectId);object.kind="particles";object.name="GPU Sparks";object.localBounds={{-.2f,0,-.2f},{.2f,.5f,.2f}};object.placement.position=sparksOptions.config.origin;object.emitter={float(sparksOptions.config.rate),sparksOptions.config.gravity,sparksOptions.config.bounce,sparksOptions.config.smoke?1.f:0.f};if(emitterObjectId)world.placements.replace(emitterObjectId,object);else emitterObjectId=world.placements.add(object);}
            else if(emitterObjectId){world.placements.remove(emitterObjectId);emitterObjectId=0;}
            std::cout<<"[editor-particles] enabled="<<sparksOptions.enabled<<" rate="<<sparksOptions.config.rate<<std::endl;
#else
            throw std::runtime_error("此构建未启用 GPU 粒子");
#endif
        };
        auto syncDynamicPlacement=[&](){
#ifdef RME_HAS_MMD
            if(mmdObjectId&&mmdModel){auto&o=world.placements.object(mmdObjectId);auto&t=o.placement;mmdModel->transformPlacement(t.position,t.scale,t.yaw*3.14159265f/180);}
#endif
#ifdef RME_HAS_PARTICLES
            if(emitterObjectId&&sparks){auto&o=world.placements.object(emitterObjectId);auto p=o.placement.position;auto old=sparksOptions.config.origin;if(p.x!=old.x||p.y!=old.y||p.z!=old.z){auto previous=sparksOptions.config;sparksOptions.config.origin=p;try{rebuildSparks();}catch(...){sparksOptions.config=previous;throw;}}}
#endif
        };
        loadPrefab=[&](const std::string&path,rme::editor::Placement where){
            auto prefab=rme::editor::readPrefab(path);auto instances=rme::editor::instantiate(prefab,where);
            for(auto&o:instances){if(o.kind!="particles"&&!std::filesystem::is_regular_file(std::filesystem::u8path(o.source)))throw std::runtime_error("套装资源不存在: "+o.source);
                if(o.kind=="mmd"&&mmdObjectId)throw std::runtime_error("当前动态 MMD 槽位已占用，请在没有动态 MMD 的场景加载此套装");
                if(o.kind=="particles"&&emitterObjectId)throw std::runtime_error("当前 Sparks 槽位已占用，请先停用粒子模块");
                if(!o.motion.empty()&&!std::filesystem::is_regular_file(std::filesystem::u8path(o.motion)))throw std::runtime_error("套装动作文件不存在");
                if(o.kind=="model")world.dataFor(o);
            }
            auto before=world.placements;std::vector<uint64_t> ids;bool madeMmd=false,madeEmitter=false;
            try {for(auto&o:instances){
                if(o.kind=="model")ids.push_back(world.placements.add(o));
                else if(o.kind=="mmd") {
                    madeMmd=true;loadEditorAsset(o.source);auto imported=world.placements.object(mmdObjectId);o.id=imported.id;o.localBounds=imported.localBounds;world.placements.replace(o.id,o);ids.push_back(o.id);madeMmd=true;
                    if(!o.motion.empty())loadEditorMotion(o.motion);
                } else {
#ifdef RME_HAS_PARTICLES
                    madeEmitter=true;sparksOptions.enabled=true;sparksOptions.config.origin=o.placement.position;sparksOptions.config.rate=uint32_t(o.emitter[0]);sparksOptions.config.gravity=o.emitter[1];sparksOptions.config.bounce=o.emitter[2];sparksOptions.config.smoke=o.emitter[3]!=0;rebuildSparks();ids.push_back(emitterObjectId);madeEmitter=true;
#else
                    throw std::runtime_error("此构建没有 GPU 粒子");
#endif
                }
            }world.syncPlacements();syncDynamicPlacement();world.placements.select(ids);project().import(path);refreshEditor();
            }catch(...){
#ifdef RME_HAS_PARTICLES
                if(madeEmitter){d->graphicsQueue().waitIdle();sparks.reset();sparksOptions.enabled=false;emitterObjectId=0;}
#endif
#ifdef RME_HAS_MMD
                if(madeMmd){
#ifdef RME_HAS_MONO
                    scriptPlugin.reset();scriptEditor.reset();
#endif
                    restoreBones();d->graphicsQueue().waitIdle();mmdRenderer.reset();mmdModel.reset();mmdObjectId=0;controls=std::make_shared<rme::mmd::ControlObjects>();if(controllerModel)controls->bindModel(rme::editor::utf8(std::filesystem::u8path(controller).filename()),*controllerModel);if(objectEffect)objectEffect->setControlObjects(controls);
#ifdef RME_HAS_MONO
                    scriptEditor=std::make_unique<rme::script::ScriptEditor>(hwnd,nullptr,false,!gameWindow);
#endif
                }
#endif
                world.placements=std::move(before);world.syncPlacements();throw;
            }
            std::cout<<"[editor-prefab] instances="<<ids.size()<<" at="<<where.position.x<<','<<where.position.y<<','<<where.position.z<<std::endl;
        };
        auto removeSceneObjects=[&](const std::vector<uint64_t>& ids){
            if(ids.empty())return;
            const auto removing=[&](uint64_t id){return id&&std::find(ids.begin(),ids.end(),id)!=ids.end();};
#ifdef RME_HAS_MONO
            if(removing(mmdObjectId)&&scriptPlugin&&scriptPlugin->busy())throw std::runtime_error("请等待插件编译结束，再删除模型");
#endif
            auto previous=world.placements;
            for(auto id:ids)world.placements.remove(id);
            try{world.syncPlacements();}catch(...){world.placements=std::move(previous);throw;}
            d->graphicsQueue().waitIdle();
            if(removing(mediumState.target)){mediumState.enabled=false;mediumState.target=0;gui->medium(mediumState);volumeRenderer.reset();volumeTarget=0;}
#ifdef RME_HAS_MMD
            if(removing(mmdObjectId)){
#ifdef RME_HAS_MONO
                scriptPlugin.reset();scriptEditor.reset();activePlugin.clear();pluginState="模型已删除；脚本插件已停止";
#endif
                restoreBones();mmdRenderer.reset();mmdModel.reset();mmdObjectId=0;mmdAsset.clear();editorModelName.clear();activeMotion.clear();activePose.clear();motionClip={};motionTime=0;
                controls=std::make_shared<rme::mmd::ControlObjects>();if(controllerModel)controls->bindModel(rme::editor::utf8(std::filesystem::u8path(controller).filename()),*controllerModel);if(objectEffect)objectEffect->setControlObjects(controls);
#ifdef RME_HAS_MONO
                scriptEditor=std::make_unique<rme::script::ScriptEditor>(hwnd,nullptr,false,!gameWindow);
#endif
#ifdef RME_HAS_PARTICLES
                if(sparks&&sparksOptions.config.meshCollision)sparks->setCollisionMesh({},{});
#endif
            }
#endif
#ifdef RME_HAS_PARTICLES
            if(removing(emitterObjectId)){sparks.reset();sparksOptions.enabled=false;emitterObjectId=0;}
#endif
            refreshEditor();std::cout<<"[editor-delete] objects="<<ids.size()<<" remaining="<<world.placements.objects().size()<<std::endl;
        };
        auto placementAction=[&](const rme::gui::Action&a){
            using A=rme::gui::ActionType;
            if(a.type==A::DeleteObjects){std::vector<uint64_t> ids;for(auto value:a.values)ids.push_back(uint64_t(value));removeSceneObjects(ids);}
            else if(a.type==A::SelectObjects){std::vector<uint64_t> ids;for(auto v:a.values)ids.push_back(uint64_t(v));world.placements.select(ids);}
            else if(a.type==A::SelectRegion){world.placements.selectRegion({{float(a.values.at(0)),float(a.values.at(1)),float(a.values.at(2))},{float(a.values.at(3)),float(a.values.at(4)),float(a.values.at(5))}},a.value!=0);}
            else if(a.type==A::PlacementMode){if(!std::isfinite(a.second)||std::abs(a.second)>100000||!std::isfinite(a.values.at(0))||a.values[0]<0||a.values[0]>10000)throw std::invalid_argument("无效摆放平面或吸附间隔");placeMode=a.value!=0;placementPlane=float(a.second);placementSnap=float(a.values[0]);}
            else if(a.type==A::ApplyPlacement){auto old=world.placements;try{world.placements.moveSelection({{float(a.values.at(0)),float(a.values.at(1)),float(a.values.at(2))},float(a.values.at(3)),float(a.values.at(4))},float(a.values.at(5)));world.syncPlacements();syncDynamicPlacement();}catch(...){world.placements=std::move(old);world.syncPlacements();syncDynamicPlacement();throw;}auto p=world.placements.pivot();std::cout<<"[editor-placement] position="<<p.x<<','<<p.y<<','<<p.z<<" selected="<<world.placements.selected().size()<<std::endl;}
            else if(a.type==A::SavePrefab){auto path=project().path(a.text);rme::editor::savePrefab(path,rme::editor::capturePrefab(world.placements));project().import(path);refreshEditor();std::cout<<"[editor-prefab] saved="<<path<<std::endl;}
            else if(a.type==A::LoadPrefab){auto p=std::filesystem::u8path(a.text);if(p.is_relative())p=std::filesystem::u8path(project().path(a.text));loadPrefab(rme::editor::utf8(p),{{float(a.values.at(0)),float(a.values.at(1)),float(a.values.at(2))},float(a.values.at(3)),float(a.values.at(4))});}
            else return false;
            refreshEditor();std::cout<<"[editor-selection] selected="<<world.placements.selected().size()<<" objects="<<world.placements.objects().size()<<std::endl;return true;
        };

        rme::platform::ExportJob exportJob;uint64_t exportSerial=0;
        std::string activeProjectFile;bool projectDirty=false;
        std::optional<rme::editor::ProjectDocument> editSnapshot;
        bool editWasDirty=false;
        std::function<void()> animeAutoKeyEdit; // set once recordEdit exists (below)
        // ---- RollingAnime: keyframe timeline driving objects, camera, lights, MMD motion and expressions,
        // plus the hand-drawn 2D cel mode.
#ifdef RME_ANIME
        const bool animeMode=true;
#else
        const bool animeMode=false;
#endif
        rme::anime::Timeline timeline;double animeFrame=0;int animeShown=-1;bool animePlaying=false,animeAutoKey=false,animeAutoKeyPending=false,animeLoaded=false,animeMotionWasPlaying=false;
        std::chrono::steady_clock::time_point animeLast=std::chrono::steady_clock::now();const void*animeMorphSource=nullptr;
        struct {bool active=false,cpu2d=false;int next=0,layer=0;std::filesystem::path folder,video;} animeExport;
        rme::ScenePostProcess::Look animeLook;                       // lines and 撮影 of the current frame
        Texture celOverlay{};BindingGroup celOverlayGroup{},celDepthGroup{};std::string celOverlayKey; // 2D cels over 3D
        HANDLE animeEncoder=nullptr;std::filesystem::path animeEncoderOutput;
        rme::anime::CelStore cels;gui->cels(&cels);
        auto timelineFile=[&]{return std::filesystem::u8path(project().root())/L"Anime"/L"timeline.rmetl";};
        auto animeMorphs=[&]{std::vector<std::string> names;
#ifdef RME_HAS_MMD
            if(mmdModel)names=mmdModel->morphNames();
#endif
            return names;};
        auto publishTimeline=[&]{if(animeMode)gui->timeline(timeline,animeFrame,animePlaying,animeMorphs());};
        // Cel shading, lines and 撮影 of frame (the "photo" track animates the 撮影 values).
        auto applyAnimeStyle=[&](double frame=-1){
            auto s=timeline.style(frame<0?animeFrame:frame);bool toon=animeMode&&s.toon;
            world.forceToon=toon;scenePost->outline(animeMode&&s.outline?s.outlineWidth:0.f);
            rme::ScenePostProcess::Look look;
            if(animeMode){look.ink={s.ink[0],s.ink[1],s.ink[2],s.trace};look.line={s.taper,animeLook.line[1],s.inner,0};look.photo={s.glow,s.diffusion,s.para,.8f};
                look.para={s.paraColor[0],s.paraColor[1],s.paraColor[2],s.paraAngle*3.14159265f/180};}
            animeLook=look;scenePost->look(look);
            float shade=0,shape=0;
            if(toon){auto b=[](float x){return std::round(std::clamp(x,0.f,1.f)*255);};shade=b(s.shadow[0])+b(s.shadow[1])*256+b(s.shadow[2])*65536;
                shape=(std::round((std::clamp(s.threshold,-1.f,1.f)+1)*500)+1)*1024+std::round(std::clamp(s.highlight,0.f,1.f)*1000);}
            if(world.toonShade!=shade||world.toonShape!=shape){world.toonShade=shade;world.toonShape=shape;world.setLights(world.lights);}
            scenePost->inkPalette(world.inkColors); // the per-material line colours the composite picks from
        };
        // Poses the scene as it is at frame (exposure applied). Quiet moves (playback, export) do not
        // refresh the editor lists on every frame: they are a playback state, not an edit.
        auto applyTimeline=[&](double frame,bool quiet=false){
            bool upToDate=quiet&&placementRevision==world.placements.revision(),moved=false,lit=false;
            auto lights=world.lights;
            std::vector<std::pair<unsigned,std::array<float,3>>> bones; // applied last, so a track beats the 动作
            for(auto&t:timeline.tracks){
                if(t.hidden)continue;auto v=timeline.sample(t,frame);if(!v)continue;auto&value=*v;
                if(auto id=rme::anime::objectId(t.target)){
                    auto&all=world.placements.objects();if(!std::any_of(all.begin(),all.end(),[&](auto&o){return o.id==*id;}))continue;
                    auto o=world.placements.object(*id);rme::editor::Placement p{{value[0],value[1],value[2]},value[3],std::max(.001f,value[4])};
                    auto&q=o.placement;if(q.position.x==p.position.x&&q.position.y==p.position.y&&q.position.z==p.position.z&&q.yaw==p.yaw&&q.scale==p.scale)continue;
                    o.placement=p;world.placements.replace(*id,std::move(o));moved=true;
                }else if(t.target=="camera"){
                    rme::preview::CameraState s;s.target={value[0],value[1],value[2]};s.yaw=value[3];s.pitch=value[4];s.distance=value[5];s.fov=value[6];
                    orbit.set(s.limited()); // a key past the camera's range must not end the program
                }else if(auto li=rme::anime::lightIndex(t.target)){
                    if(size_t(*li)>=lights.lights.size())continue;auto&l=lights.lights[size_t(*li)];
                    rme::Vec3 xyz{value[0],value[1],value[2]};
                    if(l.directional){float n=rme::length(xyz);if(n>1e-4f)l.direction=xyz*(1/n);}else l.position=xyz;
                    for(int c=0;c<3;++c)l.color[size_t(c)]=std::clamp(value[size_t(3+c)],0.f,1.f);
                    l.intensity=std::max(0.f,value[6]);lit=true;
                }
                else if(auto bi=rme::anime::boneIndex(t.target)){bones.push_back({unsigned(*bi),{value[0],value[1],value[2]}});}
                else if(auto ai=rme::anime::actorIndex(t.target)){
                    if(size_t(*ai)>=actors.size()||!actors[size_t(*ai)].skin)continue;
                    auto&a=actors[size_t(*ai)];
                    try{a.skin->place({value[0],gameplayScene.floorY,value[1]},value[2]*3.14159265f/180.f,
                                      int(std::lround(value[3])),std::max(0.f,value[4]));}
                    catch(const std::exception&e){std::cerr<<"[actor] "<<a.name<<": "<<e.what()<<std::endl;}
                }
#ifdef RME_HAS_MMD
                else if(t.target.starts_with("morph:")&&mmdModel){int m=mmdModel->findMorph(t.target.substr(6));if(m>=0)mmdModel->setMorph(uint32_t(m),std::clamp(value[0],0.f,1.f));}
#endif
            }
            if(moved){world.syncPlacements();syncDynamicPlacement();if(upToDate)placementRevision=world.placements.revision();}
            if(timeline.find("photo")>=0)applyAnimeStyle(frame);
            if(lit){try{for(auto&l:lights.lights)l.validate();world.setLights(lights);if(!quiet)gui->lighting(lights);}catch(const std::exception&e){std::cerr<<"[anime] light "<<e.what()<<std::endl;}}
#ifdef RME_HAS_MMD
            // A loaded VMD or edited clip follows the timeline clock.
            if(mmdModel&&(mmdModel->duration()>0||!motionClip.keys.empty())){
                double seconds=timeline.seconds(timeline.onN>1?double(timeline.exposed(int(std::floor(frame)))):frame);
                motionPlaying=false;
                if(!motionClip.keys.empty()){motionTime=std::fmod(seconds,motionClip.duration);applyClip();}else motionTime=seconds;
                mmdModel->seek(float(motionTime));
            }
            // 骨骼 tracks come after the 动作, so keying a bone on the timeline overrides the clip's.
            if(mmdModel)for(auto&[bone,euler]:bones){
                if(bone>=mmdModel->statistics().bones)continue;
                try{setBoneEuler(bone,euler);}catch(const std::exception&e){std::cerr<<"[anime] bone "<<e.what()<<std::endl;}
            }
#endif
        };
        // Onion skin: ghosts of every animated object a few frames before (blue) and after (green).
        auto updateGhosts=[&]{
            std::vector<std::pair<rme::editor::Object,std::array<float,3>>> ghosts;
            if(animeMode&&timeline.onion.enabled&&!timeline.mode2d&&!animePlaying&&!animeExport.active&&!playing){
                auto&all=world.placements.objects();int f=int(std::floor(animeFrame));
                for(auto&t:timeline.tracks){
                    auto id=rme::anime::objectId(t.target);if(!id||t.hidden||t.keys.empty())continue;
                    auto found=std::find_if(all.begin(),all.end(),[&](auto&o){return o.id==*id;});if(found==all.end())continue;
                    for(int side:{-1,1}){int count=side<0?timeline.onion.before:timeline.onion.after;
                        for(int k=1;k<=count&&ghosts.size()<32;++k){
                            int g=f+side*k*timeline.onion.spacing;if(g<0||g>=timeline.frames)break;
                            auto v=timeline.sample(t,g);if(!v)continue;auto o=*found;o.placement={{(*v)[0],(*v)[1],(*v)[2]},(*v)[3],std::max(.001f,(*v)[4])};
                            float fade=1.f-.35f*float(k-1)/std::max(1,count);
                            // Bright tints: the ghost goes through the same exposure and tone mapping as the scene.
                            float k=4.f*fade;ghosts.push_back({o,side<0?std::array<float,3>{.3f*k,.6f*k,1.4f*k}:std::array<float,3>{.35f*k,1.3f*k,.45f*k}});
                        }}
                }
            }
            world.setGhosts(ghosts);
        };
        auto animeSeek=[&](double frame){
            animeFrame=std::clamp(frame,0.0,double(timeline.frames-1));animeShown=timeline.exposed(int(std::floor(animeFrame)));
            applyTimeline(animeFrame);gui->timelineCursor(animeFrame,animePlaying);
        };
        auto loadTimeline=[&]{
            if(!animeMode)return;
            rme::anime::Timeline loaded;auto file=timelineFile();std::error_code missing;
            if(std::filesystem::is_regular_file(file,missing)){try{loaded=rme::anime::readTimeline(rme::editor::utf8(file));}catch(const std::exception&e){gui->feedback(std::string("时间轴文件无法读取，已用空白时间轴：")+e.what(),true);}}
            cels.open(project().root());
            timeline=std::move(loaded);animePlaying=false;animeFrame=0;animeShown=-1;applyAnimeStyle();if(!timeline.tracks.empty())animeSeek(0);publishTimeline();
            std::cout<<"[anime] timeline="<<rme::editor::utf8(file)<<" tracks="<<timeline.tracks.size()<<" frames="<<timeline.frames<<" mode2d="<<timeline.mode2d<<std::endl;
        };
        auto saveTimelineFile=[&]{if(!animeMode)return;auto file=timelineFile();rme::anime::saveTimeline(rme::editor::utf8(file),timeline);auto drawn=cels.save();std::cout<<"[anime] saved="<<rme::editor::utf8(file)<<" drawings="<<drawn<<std::endl;};
        // Records the current state of target at frame; an existing key keeps its ease.
        auto keyTarget=[&](const std::string&target,int frame,const std::vector<double>&given){
            std::vector<float> value;std::string name;
            if(auto id=rme::anime::objectId(target)){auto&o=world.placements.object(*id);auto&p=o.placement;value={p.position.x,p.position.y,p.position.z,p.yaw,p.scale};name=o.name;}
            else if(target=="camera"){auto s=orbit.state();value={s.target.x,s.target.y,s.target.z,s.yaw,s.pitch,s.distance,s.fov};name="镜头";}
            else if(auto li=rme::anime::lightIndex(target)){
                if(size_t(*li)>=world.lights.lights.size())throw std::invalid_argument("没有这个光源");auto&l=world.lights.lights[size_t(*li)];
                auto xyz=l.directional?l.direction:l.position;value={xyz.x,xyz.y,xyz.z,l.color[0],l.color[1],l.color[2],l.intensity};
                name="光源 "+std::to_string(*li+1)+(l.directional?"（方向光）":"");
            }
            else if(target=="photo"){
                // F6 / insert key on the 撮影 track records the 撮影 values the dock shows.
                if(given.empty())value={timeline.render.glow,timeline.render.diffusion,timeline.render.para};
                else if(given.size()!=3)throw std::invalid_argument("撮影关键帧需要 透过光、柔光、渐变 三个值");else for(double v:given)value.push_back(float(v));
                if(!(value[0]>=0&&value[0]<=4)||!(value[1]>=0&&value[1]<=1)||!(value[2]>=0&&value[2]<=1))throw std::invalid_argument("透过光需要 0–4，柔光与渐变需要 0–1");name="撮影";
                timeline.render.glow=value[0];timeline.render.diffusion=value[1];timeline.render.para=value[2];} // the dock keeps showing what was keyed
            else if(target=="camera2d"){if(given.size()!=4)throw std::invalid_argument("2D 镜头需要 X、Y、缩放、旋转");for(double v:given)value.push_back(float(v));if(!(value[2]>0))throw std::invalid_argument("镜头缩放必须大于 0");name="2D 镜头";}
            else if(rme::anime::isPegbar(target)){
                // 動画台 of one cel layer: it pans, zooms and turns on its own, under the 2D camera.
                auto layer=rme::anime::pegbarLayer(target);
                if(timeline.find("cel:"+layer)<0)throw std::invalid_argument("没有这个赛璐璐层："+layer);
                if(given.size()!=4)throw std::invalid_argument("動画台需要 X、Y、缩放、旋转");
                for(double v:given)value.push_back(float(v));
                if(!(value[2]>0))throw std::invalid_argument("動画台缩放必须大于 0");
                name=layer+" 動画台";}
            else if(target.starts_with("morph:")){
#ifdef RME_HAS_MMD
                if(!mmdModel)throw std::runtime_error("表情关键帧需要先载入 MMD 模型");int m=mmdModel->findMorph(target.substr(6));if(m<0)throw std::runtime_error("模型没有这个表情："+target.substr(6));
                auto w=mmdModel->morphOverride(uint32_t(m));value={w?*w:mmdModel->morphWeight(uint32_t(m))};name="表情 "+target.substr(6);
#else
                throw std::runtime_error("此版本没有 MMD 支持");
#endif
            }else if(auto bi=rme::anime::boneIndex(target)){
#ifdef RME_HAS_MMD
                if(!mmdModel)throw std::runtime_error("骨骼关键帧需要先载入 MMD 模型");
                auto names=mmdModel->boneNames();
                if(size_t(*bi)>=names.size())throw std::invalid_argument("模型没有这根骨骼");
                // F6 on the row repeats what the track already says there; the 动作 panel sends its own
                // X/Y/Z, because a bone's rotation cannot be read back out of the model as euler angles.
                if(given.empty()){int t=timeline.find(target);auto v=t<0?std::nullopt:timeline.sample(timeline.tracks[size_t(t)],frame);
                    value=v?*v:std::vector<float>{0,0,0};}
                else if(given.size()!=3)throw std::invalid_argument("骨骼关键帧需要 X、Y、Z 三个角度");
                else for(double v:given)value.push_back(float(v));
                for(float v:value)if(!(v>=-360&&v<=360))throw std::invalid_argument("骨骼旋转需要 -360–360 度");
                name="骨骼 "+names[size_t(*bi)];
#else
                throw std::runtime_error("此版本没有 MMD 支持");
#endif
            }else if(rme::anime::isCel(target))throw std::invalid_argument("赛璐璐层在画布上用「新画」或律表格子曝光");
            else throw std::invalid_argument("未知动画轨道："+target);
            auto track=timeline.ensure(target,name);auto ease=rme::anime::Ease::Linear;
            for(auto&k:timeline.tracks[track].keys)if(k.frame==frame)ease=k.ease;
            if(timeline.tracks[track].locked)throw std::runtime_error("轨道已锁定："+timeline.tracks[track].name);
            timeline.put(track,{frame,ease,std::move(value)});
        };
        auto keySelection=[&](int frame){
            auto ids=world.placements.selected();if(ids.empty())throw std::invalid_argument("请先在场景中选择要做动画的对象");
            for(auto id:ids)keyTarget(rme::anime::objectTarget(id),frame,{});return ids.size();
        };
        auto trackIndex=[&](const std::string&target){int i=timeline.find(target);if(i<0)throw std::invalid_argument("时间轴上没有这条轨道");return size_t(i);};
        auto finishEncoder=[&]{
            if(!animeEncoder||WaitForSingleObject(animeEncoder,0)!=WAIT_OBJECT_0)return;
            DWORD code=1;GetExitCodeProcess(animeEncoder,&code);CloseHandle(animeEncoder);animeEncoder=nullptr;
            if(code==0){gui->feedback("视频已导出："+rme::editor::utf8(animeEncoderOutput));std::cout<<"[anime-export] video="<<rme::editor::utf8(animeEncoderOutput)<<std::endl;}
            else {gui->feedback("ffmpeg 合成视频失败（退出码 "+std::to_string(code)+"）；PNG 序列仍在帧文件夹里",true);std::cout<<"[anime-export] ffmpeg-exit="<<code<<std::endl;}
        };
        // ffmpeg turns the PNG sequence (and the project BGM) into an MP4 when it is on PATH.
        auto encodeVideo=[&]{
            wchar_t found[MAX_PATH]{};
            if(!SearchPathW(nullptr,L"ffmpeg.exe",nullptr,MAX_PATH,found,nullptr)){gui->feedback("已导出 "+std::to_string(timeline.frames)+" 帧 PNG 到 "+rme::editor::utf8(animeExport.folder)+"。未找到 ffmpeg，装好 ffmpeg 并加入 PATH 后可自动合成 MP4");std::cout<<"[anime-export] frames="<<timeline.frames<<" ffmpeg=missing"<<std::endl;return;}
            auto q=[](const std::filesystem::path&p){return L"\""+p.wstring()+L"\"";};
            std::wstring command=L"\""+std::wstring(found)+L"\" -y -hide_banner -loglevel error -framerate "+std::to_wstring(timeline.fps)+L" -i "+q(animeExport.folder/L"frame_%05d.png");
            std::filesystem::path bgm;if(!projectAudio.bgm.empty()){bgm=std::filesystem::u8path(projectAudio.bgm);if(bgm.is_relative())bgm=std::filesystem::u8path(project().root())/bgm;std::error_code e;if(!std::filesystem::is_regular_file(bgm,e))bgm.clear();}
            if(!bgm.empty())command+=L" -i "+q(bgm)+L" -map 0:v -map 1:a -c:a aac -shortest";
            command+=L" -c:v libx264 -pix_fmt yuv420p -vf \"pad=ceil(iw/2)*2:ceil(ih/2)*2\" "+q(animeExport.video);
            STARTUPINFOW si{sizeof(si)};PROCESS_INFORMATION pi{};std::vector<wchar_t> line(command.begin(),command.end());line.push_back(0);
            if(!CreateProcessW(nullptr,line.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi)){gui->feedback("无法启动 ffmpeg；PNG 序列在 "+rme::editor::utf8(animeExport.folder),true);return;}
            CloseHandle(pi.hThread);animeEncoder=pi.hProcess;animeEncoderOutput=animeExport.video;
            gui->feedback(std::string("PNG 序列已导出，正在用 ffmpeg 合成 MP4")+(bgm.empty()?"":"（含 BGM）")+"…");std::cout<<"[anime-export] frames="<<timeline.frames<<" ffmpeg=started bgm="<<!bgm.empty()<<std::endl;
        };
        // First frame after `from` that shows something new (held frames repeat the drawing).
        auto heldUntil=[&](int from){
            bool clock=false; // an MMD motion follows the timeline clock on the timeline's own exposure
#ifdef RME_HAS_MMD
            clock=!animeExport.cpu2d&&mmdModel&&(mmdModel->duration()>0||!motionClip.keys.empty());
#endif
            int end=from+1;while(end<timeline.frames&&timeline.held(end)&&!(clock&&end%std::max(1,timeline.onN)==0))++end;return end;};
        // Writes the image as the current export frame in dir, repeated over its held frames.
        auto saveSequence=[&](const std::filesystem::path&dir,const rme::TxdTexture&image){
            std::filesystem::create_directories(dir);wchar_t name[32];swprintf(name,32,L"frame_%05d.png",animeExport.next+1);auto shot=dir/name;rme::stack::savePng(rme::editor::utf8(shot),image);
            for(int f=animeExport.next+1,end=heldUntil(animeExport.next);f<end;++f){swprintf(name,32,L"frame_%05d.png",f+1);std::filesystem::copy_file(shot,dir/name,std::filesystem::copy_options::overwrite_existing);}
        };
        auto hasCels=[&]{for(auto&t:timeline.tracks)if(rme::anime::isCel(t.target)&&!t.hidden&&!t.keys.empty())return true;return false;};
        // Layer export of the cels: every cel layer alone (each = true) or all of them together,
        // on a transparent background.
        auto saveCelLayers=[&](int w,int h,bool each){
            auto toImage=[](rme::anime::Image&&i){rme::TxdTexture t;t.width=i.width;t.height=i.height;t.rgba=std::move(i.rgba);return t;};
            if(!each){saveSequence(animeExport.folder/L"cels",toImage(rme::anime::compose(timeline,animeExport.next,cels.lookup(),w,h,{0,0,0,0})));return;}
            for(auto&layer:timeline.tracks){
                if(!rme::anime::isCel(layer.target)||layer.hidden)continue;
                // The layer itself goes out raw, so compositing it again elsewhere (After Effects)
                // can apply its opacity and blend mode there.
                auto alone=timeline;for(auto&t:alone.tracks)if(rme::anime::isCel(t.target)){if(t.target!=layer.target)t.hidden=true;else{t.opacity=1;t.blend=rme::anime::Blend::Normal;}}
                saveSequence(animeExport.folder/std::filesystem::u8path("layer_"+rme::anime::celLayer(layer.target)),toImage(rme::anime::compose(alone,animeExport.next,cels.lookup(),w,h,{0,0,0,0})));
            }
        };
        // Moves the export past the current frame and its held frames; finishes at the end.
        auto advanceExport=[&](int width,int height){
            animeExport.next=heldUntil(animeExport.next);
            if(animeExport.next>=timeline.frames){animeExport.active=false;world.hideOverlays=false;animeSeek(0);
#ifdef RME_HAS_MMD
                if(!animeExport.cpu2d)motionPlaying=animeMotionWasPlaying;
#endif
                std::cout<<"[anime-export] size="<<width<<'x'<<height<<" layers="<<timeline.exportLayers<<std::endl;encodeVideo();}
            else if(animeExport.next%12<std::max(1,timeline.onN))gui->hint("导出动画 "+std::to_string(animeExport.next)+" / "+std::to_string(timeline.frames)+" 帧");
        };
        auto keepAnimeFrame=[&](const rme::TxdTexture&image){saveSequence(animeExport.folder,image);advanceExport(image.width,image.height);};
        // 3D: the picture, then (layer export) the colour layer and the line layer of the same
        // frame, each rendered on its own pass with a transparent background.
        auto captureAnimeFrame=[&](auto texture,uint32_t width,uint32_t height){
            auto rgba=d->readTexture(texture);if(rgba.size()<size_t(width)*height*4)throw std::runtime_error("导出帧读取失败");
            rme::TxdTexture image;image.width=int(width);image.height=int(height);image.rgba.assign(rgba.begin(),rgba.begin()+size_t(width)*height*4);
            int layer=timeline.exportLayers?animeExport.layer:0;
            if(layer==0)for(size_t i=3;i<image.rgba.size();i+=4)image.rgba[i]=255;
            if(!timeline.exportLayers){keepAnimeFrame(image);return;}
            if(layer==0){saveSequence(animeExport.folder,image);if(timeline.celsOver3d&&hasCels())saveCelLayers(int(width),int(height),false);animeExport.layer=1;return;}
            saveSequence(animeExport.folder/(layer==1?L"color":L"line"),image);
            if(layer==1){animeExport.layer=2;return;}
            animeExport.layer=0;advanceExport(int(width),int(height));
        };
        // 2D: the frame is composed on the CPU from the drawings, at any size.
        auto composeAnimeFrame=[&]{
            int w=timeline.exportWidth?timeline.exportWidth:timeline.paperWidth,h=timeline.exportWidth?timeline.exportHeight:timeline.paperHeight;
            auto frame=rme::anime::compose(timeline,animeExport.next,cels.lookup(),w,h);
            if(timeline.exportLayers)saveCelLayers(w,h,true);
            rme::TxdTexture image;image.width=frame.width;image.height=frame.height;image.rgba=std::move(frame.rgba);keepAnimeFrame(image);
        };
        auto animeTick=[&]{
            if(!animeMode)return;
            if(!animeLoaded){animeLoaded=true;loadTimeline();}
            finishEncoder();
            if(const void*source=
#ifdef RME_HAS_MMD
                mmdModel.get()
#else
                nullptr
#endif
                ;source!=animeMorphSource){animeMorphSource=source;publishTimeline();}
            if(animeAutoKeyPending){animeAutoKeyPending=false;try{if(animeAutoKeyEdit)animeAutoKeyEdit();publishTimeline();projectDirty=true;}catch(const std::exception&e){gui->feedback(e.what(),true);}}
            if(playing){animePlaying=false;updateGhosts();return;}
            if(animeExport.active){animeFrame=animeExport.next;if(animeExport.cpu2d){composeAnimeFrame();}else applyTimeline(animeFrame,true);return;}
            auto now=std::chrono::steady_clock::now();double dt=std::chrono::duration<double>(now-animeLast).count();animeLast=now;
            updateGhosts();
            if(!animePlaying)return;
            animeFrame+=std::min(dt,.25)*timeline.fps;if(animeFrame>=timeline.frames)animeFrame=std::fmod(animeFrame,double(timeline.frames));
            int shown=timeline.exposed(int(std::floor(animeFrame)));
            if(shown!=animeShown||timeline.onN==1||timeline.mixedExposure()){animeShown=shown;applyTimeline(animeFrame,true);}
            gui->timelineCursor(animeFrame,true);
        };
        // Timeline edits that go into undo / redo, with their labels.
        auto animeEditLabel=[](const rme::gui::Action&a)->const char*{using A=rme::gui::ActionType;switch(a.type){
            case A::AnimeKey:return "动画关键帧";case A::AnimeDeleteKey:return "删除动画关键帧";case A::AnimeMoveKey:return "移动关键帧";case A::AnimeEase:return "补间缓动";
            case A::AnimeTrack:return "动画轨道";case A::AnimeSettings:return "时间轴设置";case A::AnimeStyle:return "动漫渲染";case A::AnimeOptions:return "动画选项";
            case A::AnimeMode2D:return "2D 作画模式";case A::AnimeLook:return "动漫风格 / 撮影";case A::AnimeExpose:return "律表曝光";case A::AnimeLayer:return "新建赛璐璐层";
            case A::AnimeMaterial:return a.extra=="clear"?"清除物件色指定":"物件色指定";case A::AnimePalette:return "色指定表改色";
            case A::AnimeStylePreset:return "画风预设";case A::AnimeActorTracks:return "演员轨道";
            case A::AnimeMorph:return a.second!=0?"表情关键帧":nullptr;default:return nullptr;}};
        auto animeAction=[&](const rme::gui::Action&action)->bool{
            using A=rme::gui::ActionType;
            if(action.type==A::ApplyPlacement&&animeMode&&animeAutoKey)animeAutoKeyPending=true;
            if(action.type<A::AnimeSeek)return false;
            if(!animeMode)throw std::runtime_error("时间轴只在 RollingAnime 中可用");
            if(playing&&action.type!=A::AnimeExportSheet)throw std::runtime_error("请先停止游玩，再编辑动画");
            if(animeExport.active)throw std::runtime_error("正在导出动画，请稍候");
            int frame=std::clamp(int(std::floor(action.value)),0,timeline.frames-1);
            auto edited=[&](const std::string&what){projectDirty=true;publishTimeline();std::cout<<"[anime] "<<what<<" frame="<<frame+1<<" tracks="<<timeline.tracks.size()<<std::endl;};
            auto whole=[](double x,const char*what,int lo,int hi){if(!std::isfinite(x)||x!=std::floor(x)||x<lo||x>hi)throw std::invalid_argument(std::string(what)+"需要 "+std::to_string(lo)+"–"+std::to_string(hi)+" 的整数");return int(x);};
            switch(action.type){
            case A::AnimeSeek:animePlaying=false;animeSeek(action.value);break;
            case A::AnimePlay:animePlaying=action.value<0?!animePlaying:action.value>0;animeLast=std::chrono::steady_clock::now();if(animePlaying&&int(animeFrame)>=timeline.frames-1)animeFrame=0;animeShown=-1;gui->timelineCursor(animeFrame,animePlaying);if(!animePlaying)refreshEditor();std::cout<<"[anime] playing="<<animePlaying<<std::endl;break;
            case A::AnimeKey:{
                if(action.text.empty()){auto n=keySelection(frame);edited("key objects="+std::to_string(n));}
                else {keyTarget(action.text,frame,action.values);edited("key "+action.text);}
                gui->feedback("第 "+std::to_string(frame+1)+" 帧已记录关键帧");break;}
            case A::AnimeDeleteKey:{auto i=trackIndex(action.text);if(timeline.tracks[i].locked)throw std::runtime_error("轨道已锁定");if(!timeline.erase(i,frame))throw std::invalid_argument("这一帧没有关键帧");edited("delete "+action.text);applyTimeline(animeFrame);break;}
            case A::AnimeMoveKey:{auto i=trackIndex(action.text);if(timeline.tracks[i].locked)throw std::runtime_error("轨道已锁定");int to=std::clamp(int(std::floor(action.second)),0,timeline.frames-1);timeline.move(i,frame,to);edited("move "+action.text+" to="+std::to_string(to+1));applyTimeline(animeFrame);break;}
            case A::AnimeEase:{auto i=trackIndex(action.text);int e=int(action.second);if(e<0||e>=int(rme::anime::easeCount))throw std::invalid_argument("无效补间缓动");if(!timeline.setEase(i,frame,rme::anime::Ease(e)))throw std::invalid_argument("这一帧没有关键帧");edited(std::string("ease ")+rme::anime::easeName(rme::anime::Ease(e)));applyTimeline(animeFrame);break;}
            case A::AnimeTrack:{auto i=trackIndex(action.text);auto&t=timeline.tracks[i];
                if(action.extra=="hide")t.hidden=!t.hidden;else if(action.extra=="lock")t.locked=!t.locked;
                else if(action.extra=="delete")timeline.tracks.erase(timeline.tracks.begin()+std::ptrdiff_t(i));
                else if(action.extra=="up"){if(i==0)throw std::invalid_argument("已经在最上层");std::swap(timeline.tracks[i],timeline.tracks[i-1]);}
                else if(action.extra=="down"){if(i+1>=timeline.tracks.size())throw std::invalid_argument("已经在最下层");std::swap(timeline.tracks[i],timeline.tracks[i+1]);}
                else if(action.extra.size()==3&&action.extra.starts_with("on")&&action.extra[2]>='0'&&action.extra[2]<='4'){if(t.locked)throw std::runtime_error("轨道已锁定");t.onN=action.extra[2]-'0';animeShown=-1;}
                else if(action.extra.starts_with("blend")){if(t.locked)throw std::runtime_error("轨道已锁定");if(!rme::anime::isCel(t.target))throw std::invalid_argument("合成模式只用于赛璐璐层");
                    auto n=action.extra.substr(5);if(n.size()!=1||n[0]<'0'||n[0]>='0'+char(rme::anime::blendCount))throw std::invalid_argument("未知合成模式");t.blend=rme::anime::Blend(n[0]-'0');celOverlayKey.clear();}
                else if(action.extra.starts_with("alpha")){if(t.locked)throw std::runtime_error("轨道已锁定");if(!rme::anime::isCel(t.target))throw std::invalid_argument("不透明度只用于赛璐璐层");
                    int percent=whole(std::stod(action.extra.substr(5)),"不透明度",0,100);t.opacity=float(percent)/100;celOverlayKey.clear();}
                else if(action.extra=="bake"){if(t.locked)throw std::runtime_error("轨道已锁定");if(rme::anime::isCel(t.target))throw std::invalid_argument("赛璐璐层本来就是定格的原画");
                    int step=std::max(2,timeline.exposure(t));auto n=timeline.bake(i,step);gui->feedback("已转为每 "+std::to_string(step)+" 帧一张的定格关键帧（含原关键帧与动作极点），共 "+std::to_string(n)+" 个");}
                else if(action.extra=="insert"||action.extra=="remove"){
                    // 律表: open or close one cell of this layer, the frames after it moving along.
                    if(t.locked)throw std::runtime_error("层已锁定");
                    auto moved=timeline.shift(i,frame,action.extra=="insert"?1:-1);
                    gui->feedback(std::string(action.extra=="insert"?"已插入一格，后面 ":"已删掉这一格，后面 ")+std::to_string(moved)+" 格跟着移动");}
                else throw std::invalid_argument("未知轨道操作");edited("track "+action.extra);applyTimeline(animeFrame);break;}
            case A::AnimeSettings:{
                auto next=timeline;auto v=action.values;if(v.size()!=3)throw std::invalid_argument("时间轴设置不完整");
                next.fps=whole(v[0],"帧率",1,120);next.frames=whole(v[1],"总帧数",1,100000);next.onN=whole(v[2],"拍数",1,4);
                int dropped=0;for(auto&t:next.tracks){auto before=t.keys.size();std::erase_if(t.keys,[&](auto&k){return k.frame>=next.frames;});dropped+=int(before-t.keys.size());}
                next.validate();timeline=std::move(next);if(animeFrame>=timeline.frames)animeFrame=timeline.frames-1;animeShown=-1;applyTimeline(animeFrame);
                edited("settings fps="+std::to_string(timeline.fps)+" frames="+std::to_string(timeline.frames)+" on="+std::to_string(timeline.onN));
                if(dropped)gui->feedback("缩短时间轴移除了 "+std::to_string(dropped)+" 个超出范围的关键帧");break;}
            case A::AnimeStyle:{auto v=action.values;if(v.size()!=3||!std::isfinite(v[2])||v[2]<0||v[2]>8)throw std::invalid_argument("描边粗细需要 0–8");timeline.render={v[0]!=0,v[1]!=0,float(v[2])};applyAnimeStyle();edited(std::string("style toon=")+(timeline.render.toon?"1":"0")+" outline="+(timeline.render.outline?"1":"0"));break;}
            case A::AnimeOptions:{
                auto v=action.values;if(v.size()!=8)throw std::invalid_argument("动画选项不完整");auto next=timeline;
                next.onion={v[0]!=0,whole(v[1],"前残影数",0,5),whole(v[2],"后残影数",0,5),whole(v[3],"残影间隔",1,100)};
                next.exportWidth=whole(v[4],"导出宽度",0,7680);next.exportHeight=whole(v[5],"导出高度",0,4320);
                if((next.exportWidth==0)!=(next.exportHeight==0))throw std::invalid_argument("导出宽高要么都填，要么都填 0（跟随视口 / 画纸）");
                if(next.exportWidth&&(next.exportWidth<16||next.exportHeight<16))throw std::invalid_argument("导出尺寸至少 16×16");
                next.paperWidth=whole(v[6],"画纸宽度",64,4096);next.paperHeight=whole(v[7],"画纸高度",64,4096);
                next.validate();timeline=std::move(next);
                edited("options onion="+std::to_string(timeline.onion.enabled)+" export="+std::to_string(timeline.exportWidth)+"x"+std::to_string(timeline.exportHeight)+" paper="+std::to_string(timeline.paperWidth)+"x"+std::to_string(timeline.paperHeight));break;}
            case A::AnimeLook:{
                auto v=action.values;if(v.size()!=20&&v.size()!=21)throw std::invalid_argument("动漫风格设置不完整");for(double x:v)if(!std::isfinite(x))throw std::invalid_argument("动漫风格需要数字");
                auto next=timeline;auto&r=next.render;auto f=[&](size_t k){return float(v[k]);};
                r.shadow={f(0),f(1),f(2)};r.threshold=f(3);r.highlight=f(4);r.ink={f(5),f(6),f(7)};r.trace=f(8);r.taper=f(9);r.inner=f(10);
                r.glow=f(11);r.diffusion=f(12);r.para=f(13);r.paraColor={f(14),f(15),f(16)};r.paraAngle=f(17);next.exportLayers=v[18]!=0;next.celsOver3d=v[19]!=0;next.celsInPhoto=v.size()>20&&v[20]!=0;
                try{next.validate();}catch(const std::exception&e){throw std::invalid_argument(std::string("动漫风格数值超出范围：")+e.what());}
                timeline=std::move(next);applyAnimeStyle();
                edited("look glow="+std::to_string(timeline.render.glow)+" layers="+std::to_string(timeline.exportLayers)+" over3d="+std::to_string(timeline.celsOver3d)+" inphoto="+std::to_string(timeline.celsInPhoto));break;}
            case A::AnimeMaterial:{
                if(world.placements.selected().empty())throw std::runtime_error("请先在场景里选择要设色指定的物件");
                bool clear=action.extra=="clear";
                if(!clear&&(action.extra!="apply"||action.values.size()!=8))throw std::invalid_argument("色指定不完整");
                auto before=world.placements;int changed=0;
                try{
                    for(auto id:world.placements.selected()){
                        auto o=world.placements.object(id);
                        if(o.kind!="model")throw std::runtime_error("色指定仅适用于静态模型");
                        rme::editor::Material m=o.material.value_or(rme::editor::Material{});
                        auto&v=action.values;
                        if(clear){m.toon=false;m.inked=false;}
                        else {m.toon=m.inked=true;m.shadow={float(v[0]),float(v[1]),float(v[2])};m.threshold=float(v[3]);
                            m.highlight=float(v[4]);m.ink={float(v[5]),float(v[6]),float(v[7])};}
                        m.validate();
                        // Clearing the 色指定 of an object that had no material override of its own
                        // leaves it with none, rather than with a default one.
                        if(m==rme::editor::Material{})o.material.reset();else o.material=m;
                        world.placements.replace(id,std::move(o));++changed;
                    }
                    world.syncPlacements();
                }catch(...){world.placements=std::move(before);world.syncPlacements();throw;}
                projectDirty=true;refreshEditor();applyAnimeStyle();
                gui->feedback(clear?"所选物件改回项目的色指定，共 "+std::to_string(changed)+" 个"
                                   :"所选物件用上这套色指定，共 "+std::to_string(changed)+" 个");
                std::cout<<"[anime-material] "<<action.extra<<" objects="<<changed<<" palette="<<world.inkColors.size()<<std::endl;break;}
            case A::AnimeMode2D:{
                timeline.mode2d=action.value!=0;animePlaying=false;
                // A fresh 2D sheet starts with the usual layers: A and B cels over the background.
                if(timeline.mode2d&&std::none_of(timeline.tracks.begin(),timeline.tracks.end(),[](auto&t){return rme::anime::isCel(t.target);})){
                    std::vector<rme::anime::Track> layers;for(auto name:{"A","B","BG"}){rme::anime::Track t;t.name=name;t.target=std::string("cel:")+name;layers.push_back(t);}
                    timeline.tracks.insert(timeline.tracks.begin(),layers.begin(),layers.end());
                }
                edited(std::string("mode2d=")+(timeline.mode2d?"1":"0"));break;}
            case A::AnimeLayer:{
                if(action.extra!="add")throw std::invalid_argument("未知层操作");
                auto name=action.text;if(name.empty()||name.size()>64||name.find_first_of("\\/:*?\"<>|")!=std::string::npos)throw std::invalid_argument("层名不能为空，也不能含 \\ / : * ? \" < > |");
                if(timeline.find("cel:"+name)>=0)throw std::invalid_argument("已有同名层："+name);
                rme::anime::Track t;t.name=name;t.target="cel:"+name;timeline.tracks.insert(timeline.tracks.begin(),t);edited("layer add "+name);break;}
            case A::AnimeActorTracks:{
                // 三渲二: one track per actor, keyed on this frame where the scene stands it.
                if(timeline.mode2d)throw std::runtime_error("2D 作画模式里没有 3D 演员");
                if(actors.empty())throw std::invalid_argument("场景里没有演员：在场景文件里写 actor \"角色.glb\" x z 高度 朝向");
                int added=0;
                for(size_t k=0;k<actors.size();++k){
                    auto target=rme::anime::actorTarget(unsigned(k));
                    if(timeline.find(target)>=0)continue;
                    auto i=timeline.ensure(target,actors[k].name);
                    timeline.put(i,{frame,rme::anime::Ease::Linear,{actors[k].home.x,actors[k].home.z,actors[k].yaw,0,0}});
                    ++added;
                }
                if(!added)throw std::invalid_argument("每个演员都已经有轨道了");
                edited("actor tracks="+std::to_string(added));
                gui->feedback("已为 "+std::to_string(added)+" 位演员建立轨道");break;}
            case A::AnimeExpose:{
                auto target="cel:"+action.text;if(!rme::anime::isCel(target))throw std::invalid_argument("请先选一个赛璐璐层");
                int number=int(action.second);if(action.second!=std::floor(action.second)||number<-1||number>9999)throw std::invalid_argument("原画编号需要 0–9999");
                auto i=timeline.ensure(target,action.text);if(timeline.tracks[i].locked)throw std::runtime_error("层已锁定");
                if(number<0){if(!timeline.erase(i,frame))throw std::invalid_argument("这一帧没有曝光");}
                else timeline.put(i,{frame,rme::anime::Ease::Hold,{float(number)}});
                edited("expose "+action.text+" drawing="+std::to_string(number));break;}
            case A::AnimeStylePreset:{
                // 画风: 低画质 / アニメ風 / 高画质 — one look for the whole cut, 撮影 included.
                auto i=size_t(std::max(0.0,action.value));
                if(i>=rme::anime::stylePresetCount)throw std::invalid_argument("没有这个画风预设");
                timeline.render=rme::anime::stylePreset(i);
                applyAnimeStyle();projectDirty=true;
                edited(std::string("preset ")+rme::anime::stylePresetName(i));
                gui->feedback(std::string("画风：")+rme::anime::stylePresetName(i));
                publishTimeline();break;}
            case A::AnimePalette:{
                // 色指定表: the palette and the drawings are apart, so a colour can change after
                // the fact and every drawing painted with it follows.
                int i=int(action.value);
                if(i<0||size_t(i)>=timeline.palette.size())throw std::invalid_argument("色指定表里没有这一色");
                if(action.values.size()!=4)throw std::invalid_argument("色指定需要 R、G、B、A 四个值");
                std::array<uint8_t,4> next{};
                for(size_t c=0;c<4;++c){int v=whole(action.values[c],"色指定",0,255);next[c]=uint8_t(v);}
                auto&style=timeline.palette[size_t(i)];auto before=style.color;
                if(before==next){gui->feedback("颜色没有变");break;}
                style.color=next;
                std::vector<std::string> layers;
                for(auto&t:timeline.tracks)if(rme::anime::isCel(t.target))layers.push_back(rme::anime::celLayer(t.target));
                auto drawings=cels.recolor(layers,uint8_t(i+1),before,next);
                celOverlayKey.clear();projectDirty=true;
                edited("palette "+std::to_string(i)+" drawings="+std::to_string(drawings));
                gui->feedback("已改色："+style.name+"，"+std::to_string(drawings)+" 张原画跟着变");
                publishTimeline();break;}
            case A::AnimeDrawn:projectDirty=true;std::cout<<"[anime] drawn "<<action.text<<'-'<<int(action.value)<<std::endl;break;
            case A::AnimeMorph:{
#ifdef RME_HAS_MMD
                if(!mmdModel)throw std::runtime_error("请先载入 MMD 模型");int m=mmdModel->findMorph(action.text);if(m<0)throw std::invalid_argument("模型没有这个表情："+action.text);
                mmdModel->setMorph(uint32_t(m),float(std::clamp(action.value,0.0,1.0)));
                if(action.second!=0){keyTarget("morph:"+action.text,int(std::floor(animeFrame)),{});frame=int(std::floor(animeFrame));edited("key morph:"+action.text);gui->feedback("第 "+std::to_string(frame+1)+" 帧已记录表情「"+action.text+"」");}
#else
                throw std::runtime_error("此版本没有 MMD 支持");
#endif
                break;}
            case A::AnimeAutoKey:animeAutoKey=action.value!=0;gui->feedback(animeAutoKey?"自动关键帧已开启：应用变换时会在当前帧记录关键帧":"自动关键帧已关闭");break;
            case A::AnimeExportSheet:{auto path=std::filesystem::u8path(action.text);if(path.empty())throw std::invalid_argument("请指定律表文件");std::ofstream out(path,std::ios::binary|std::ios::trunc);out<<rme::anime::timesheetCsv(timeline);if(!out)throw std::runtime_error("无法写入律表："+action.text);gui->feedback("律表已导出："+action.text);std::cout<<"[anime-export] timesheet="<<action.text<<std::endl;break;}
            case A::AnimeExportVideo:{
                if(animeEncoder)throw std::runtime_error("上一段视频还在合成，请稍候");
                auto video=std::filesystem::u8path(action.text);if(video.empty())throw std::invalid_argument("请指定视频文件");if(video.extension().empty())video+=L".mp4";
                auto folder=video.parent_path()/(video.stem().wstring()+L"_frames");std::filesystem::create_directories(folder);
                auto frameFile=[](const std::filesystem::directory_entry&e){return e.is_regular_file()&&e.path().extension()==L".png"&&e.path().filename().wstring().starts_with(L"frame_");};
                for(auto&e:std::filesystem::directory_iterator(folder)){
                    if(frameFile(e))std::filesystem::remove(e.path());
                    // Layer folders of an earlier export (colour / line / cels / layer_<name>): their frames only.
                    else if(auto n=e.path().filename().wstring();e.is_directory()&&(n==L"color"||n==L"line"||n==L"cels"||n.starts_with(L"layer_")))
                        for(auto&inner:std::filesystem::directory_iterator(e.path()))if(frameFile(inner))std::filesystem::remove(inner.path());
                }
                animePlaying=false;animeExport.cpu2d=timeline.mode2d;
#ifdef RME_HAS_MMD
                /* Free-running MMD motion would differ on every export; frames follow the timeline only. */
                if(!animeExport.cpu2d){animeMotionWasPlaying=motionPlaying;motionPlaying=false;}
#endif
                animeExport.active=true;animeExport.next=0;animeExport.layer=0;animeExport.folder=folder;animeExport.video=video;world.hideOverlays=true;world.setGhosts({});
                gui->feedback("开始导出 "+std::to_string(timeline.frames)+" 帧（"+std::to_string(timeline.fps)+" fps）到 "+rme::editor::utf8(folder));std::cout<<"[anime-export] start frames="<<timeline.frames<<" mode2d="<<animeExport.cpu2d<<" folder="<<rme::editor::utf8(folder)<<std::endl;break;}
            default:return false;
            }
            return true;
        };

        gui->gameplay(characterAsset,gameAssembly,{characterClips.idle,characterClips.walk,characterClips.run});gui->playState(playing);
        auto previousCamera=orbit.state();
        auto captureProject=[&](){
            rme::editor::ProjectDocument doc;doc.scenery=scenery;if(animeMode)doc.animeTimeline=rme::anime::timelineText(timeline);doc.avgScript=avgScript;doc.avgEnabled=avgEnabled;doc.menuDesign=menuText;doc.stack=stackOptions;doc.audio=projectAudio;doc.character=characterAsset;doc.gameplayAssembly=gameAssembly;doc.locomotionClips={characterClips.idle,characterClips.walk,characterClips.run};doc.spectrum=spectrumState;doc.lighting=world.lights;doc.medium=mediumState;doc.root=project().root();doc.activeMotion=activeMotion;doc.activePose=activePose;doc.scene=rme::editor::utf8(std::filesystem::absolute(std::filesystem::u8path(scene)).lexically_normal());doc.objects=world.placements.objects();doc.selection=world.placements.selected();doc.sceneModelsIncluded=world.editorScene;doc.camera=orbit.state();doc.clip=motionClip;doc.motionTime=motionTime;doc.motionPlaying=motionPlaying;doc.worldTime=worldClock.seconds();doc.timeScale=worldClock.scale();doc.placementMode=placeMode;doc.plane=placementPlane;doc.snap=placementSnap;doc.streaming=world.streamConfig();
#ifdef RME_HAS_PARTICLES
            auto&config=sparksOptions.config;doc.particlePhysics={config.floor,config.gravity,config.drag,config.bounce,config.friction,config.burst?1.f:0.f};doc.particleCapacity=config.capacity;doc.particleSeed=config.seed;doc.particleRate=config.rate;doc.particleOrigin=config.origin;doc.particleSmoke=config.smoke;doc.particleMeshCollision=config.meshCollision;
#endif
            return doc;
        };
        auto saveEditorProject=[&](const std::string&file){
            auto requested=std::filesystem::u8path(file);if(requested.is_relative())requested=std::filesystem::u8path(project().root())/requested;auto path=rme::editor::utf8(std::filesystem::absolute(requested).lexically_normal());auto doc=playing&&editSnapshot?*editSnapshot:captureProject();rme::editor::saveProject(path,doc);saveTimelineFile();if(playing&&editSnapshot)editWasDirty=false;activeProjectFile=path;projectDirty=false;previousCamera=orbit.state();gui->projectSaved(activeProjectFile);refreshEditor();std::cout<<"[project] saved="<<path<<" objects="<<doc.objects.size()<<std::endl;
        };
        auto allowProjectChange=[&](){
            if(!gui->created()||!projectDirty||discardOnClose)return true;
            auto decision=MessageBoxW(GetAncestor(hwnd,GA_ROOT),L"当前项目有未保存的修改。是否先保存？",L"RME 项目",MB_YESNOCANCEL|MB_ICONQUESTION);
            if(decision==IDCANCEL)return false;if(decision==IDNO)return true;
            auto file=activeProjectFile.empty()?gui->projectDialog(true):activeProjectFile;if(file.empty())return false;saveEditorProject(file);return true;
        };
        rme::editor::EditHistory history;uint64_t gesture=1,spectrumGesture=0;double spectrumEdited=-1;
        auto applyProject=[&](rme::editor::ProjectDocument doc,const std::string&path){
            auto candidateRoot=std::make_unique<rme::editor::Project>(doc.root);
            auto candidateWorld=std::make_unique<Scene>(*d,sunEnabled);candidateWorld->gpuDriven=gpuDriven;candidateWorld->lodEnabled=lodEnabled;candidateWorld->loadProject(doc.scene,doc.objects,doc.selection,doc.streaming,doc.sceneModelsIncluded);
            auto candidateCharacterPath=playing&&frame==0&&doc.character.empty()?characterAsset:doc.character;
            std::unique_ptr<PlayCharacter> candidateCharacter;
            if(!candidateCharacterPath.empty()&&!networkOptions.enabled){candidateCharacter=std::make_unique<PlayCharacter>(*d,candidateCharacterPath,runtimeShaderDirectory,rme::LocomotionClips{doc.locomotionClips[0],doc.locomotionClips[1],doc.locomotionClips[2]});candidateCharacter->setLodEnabled(lodEnabled);}
            rme::SceneDocument candidateGameplayScene;if(!rme::readSceneDocument(doc.scene,candidateGameplayScene))throw std::runtime_error("无法读取项目游玩场景");
            uint64_t actorId=0,emitterId=0;
            for(auto&o:doc.objects){if(o.kind=="mmd")actorId=o.id;else if(o.kind=="particles")emitterId=o.id;}
#ifdef RME_HAS_MMD
            std::unique_ptr<rme::mmd::Model> candidateModel;std::unique_ptr<rme::mmd::Renderer> candidateRenderer;
            if(actorId){auto&o=candidateWorld->placements.object(actorId);candidateModel=std::make_unique<rme::mmd::Model>(o.source);candidateModel->place({},2.4f);if(!doc.activeMotion.empty())candidateModel->loadMotion(doc.activeMotion);if(!doc.activePose.empty())candidateModel->loadPose(doc.activePose);
                for(auto&k:doc.clip.keys)if(k.bone>=candidateModel->statistics().bones)throw std::invalid_argument("项目关键帧引用了不存在的骨骼");
                candidateModel->transformPlacement(o.placement.position,o.placement.scale,o.placement.yaw*3.14159265f/180);candidateModel->seek(float(doc.motionTime));candidateRenderer=std::make_unique<rme::mmd::Renderer>(*d,*candidateModel,runtimeShaderDirectory,Format::RGBA16Float);}
#else
            if(actorId)throw std::runtime_error("当前构建不支持项目中的 MMD 模型");
#endif
#ifdef RME_HAS_PARTICLES
            auto candidateConfig=sparksOptions.config;candidateConfig.capacity=doc.particleCapacity;candidateConfig.seed=doc.particleSeed;candidateConfig.rate=doc.particleRate;candidateConfig.origin=doc.particleOrigin;candidateConfig.smoke=doc.particleSmoke;candidateConfig.meshCollision=doc.particleMeshCollision;candidateConfig.floor=doc.particlePhysics[0];candidateConfig.gravity=doc.particlePhysics[1];candidateConfig.drag=doc.particlePhysics[2];candidateConfig.bounce=doc.particlePhysics[3];candidateConfig.friction=doc.particlePhysics[4];candidateConfig.burst=doc.particlePhysics[5]!=0;
            std::unique_ptr<rme::particles::Sparks> candidateSparks;if(emitterId){auto&o=candidateWorld->placements.object(emitterId);candidateConfig.origin=o.placement.position;candidateConfig.rate=uint32_t(o.emitter[0]);candidateConfig.gravity=o.emitter[1];candidateConfig.bounce=o.emitter[2];candidateConfig.smoke=o.emitter[3]!=0;candidateConfig.validate();candidateSparks=std::make_unique<rme::particles::Sparks>(*d,candidateConfig,runtimeShaderDirectory,Format::RGBA16Float,candidateWorld->colliders);
#ifdef RME_HAS_MMD
                if(candidateModel&&candidateConfig.meshCollision)candidateSparks->setCollisionMesh(candidateModel->vertices(),candidateModel->indices());
#endif
            }
#else
            if(emitterId)throw std::runtime_error("当前构建不支持项目中的 GPU 粒子");
#endif
            // All fallible parsing/model/GPU construction has completed. Commit on the render thread.
            d->graphicsQueue().waitIdle();
#ifdef RME_HAS_MONO
            scriptPlugin.reset();scriptEditor.reset();activePlugin.clear();pluginState="项目已打开；脚本插件等待手动启用";
#endif
            restoreBones();
#ifdef RME_HAS_MMD
            mmdRenderer.reset();mmdModel.reset();mmdModel=std::move(candidateModel);mmdRenderer=std::move(candidateRenderer);controls=std::make_shared<rme::mmd::ControlObjects>();if(controllerModel)controls->bindModel(rme::editor::utf8(std::filesystem::u8path(controller).filename()),*controllerModel);
            if(mmdModel){auto&o=candidateWorld->placements.object(actorId);mmdObjectName=o.name;editorModelName=o.source;controls->bindModel(mmdObjectName,*mmdModel);if(objectEffect){objectEffect->setControlObjects(controls,mmdObjectName);mmdRenderer->setEffect(objectEffect.get());}}else {mmdObjectName.clear();editorModelName.clear();if(objectEffect)objectEffect->setControlObjects(controls);}
#endif
#ifdef RME_HAS_PARTICLES
            sparks=std::move(candidateSparks);sparksOptions.config=candidateConfig;sparksOptions.enabled=bool(sparks);
#endif
            avgScript=doc.avgScript;avgEnabled=doc.avgEnabled;gui->avg(avgScript,avgEnabled);setMenus(doc.menuDesign);gui->menus(menuText);stackOptions=doc.stack;gui->stack(stackOptions);failedStacks.clear();projectAudio=doc.audio;gui->audio(projectAudio);
            character=std::move(candidateCharacter);characterAsset=candidateCharacterPath;if(!(playing&&frame==0&&doc.gameplayAssembly.empty()))gameAssembly=doc.gameplayAssembly;characterClips={doc.locomotionClips[0],doc.locomotionClips[1],doc.locomotionClips[2]};gameplayScene=std::move(candidateGameplayScene);
            if(!playing){characterPosition={gameplayScene.spawn.x,gameplayScene.floorY+.03f,gameplayScene.spawn.y};characterYaw=0;}if(character)character->reset(characterPosition,characterYaw);
            gui->gameplay(characterAsset,gameAssembly,doc.locomotionClips);
            networkView.reset();world.swapContent(*candidateWorld);if(networkOptions.enabled)networkView=std::make_unique<rme::net::View>(*d,world.pipeline,world.white);editorProject=std::move(candidateRoot);mmdObjectId=actorId;emitterObjectId=emitterId;motionClip=std::move(doc.clip);motionTime=doc.motionTime;motionPlaying=doc.motionPlaying;applyClip();
#ifdef RME_HAS_MMD
            if(mmdModel)mmdModel->seek(float(motionTime));
#endif
#ifdef RME_HAS_MONO
            scriptEditor=std::make_unique<rme::script::ScriptEditor>(hwnd,mmdModel.get(),false,!gameWindow);
#endif
            world.setLights(doc.lighting);gui->lighting(doc.lighting);scenery=doc.scenery;if(auto failed=applyScenery();!failed.empty())gui->feedback(failed,true);mediumState=doc.medium;gui->medium(mediumState);volumeRenderer.reset();volumeTarget=0;
            spectrumState=doc.spectrum;gui->spectrum(spectrumState);
            scene=doc.scene;activeMotion=doc.activeMotion;activePose=doc.activePose;streamOptions=doc.streaming;orbit.restore(doc.camera);previousCamera=doc.camera;worldClock.adopt(doc.worldTime);worldClock.setScale(runtimeMode&&doc.timeScale==0?1:doc.timeScale);placeMode=doc.placementMode;placementPlane=doc.plane;placementSnap=doc.snap;gui->placementMode(placeMode,placementPlane,placementSnap);activeProjectFile=path;projectDirty=false;gui->projectInformation(path,false);refreshEditor();
        };
        auto openEditorProject=[&](const std::string&file,bool approved=false){
            auto path=rme::editor::utf8(std::filesystem::absolute(std::filesystem::u8path(file)).lexically_normal());auto doc=rme::editor::readProject(path);
            if(playing&&frame)throw std::runtime_error("请先停止游玩，再打开项目");
            if(networkOptions.enabled&&frame)throw std::runtime_error("请先退出联机会话，再打开项目");
            if(!approved&&!allowProjectChange())return;
            applyProject(std::move(doc),path);history.clear();if(animeLoaded)loadTimeline();
            std::cout<<"[project] opened="<<path<<" objects="<<world.placements.objects().size()<<" keys="<<motionClip.keys.size()<<std::endl;
            if(useSettings){
                settings.lastProject=path;saveSettings();
#ifdef RME_HAS_MONO
                // Importers of the previous project's own plugins do not carry over.
                auto listed=allPlugins();
                std::erase_if(importers,[&](auto&i){return std::none_of(listed.begin(),listed.end(),[&](auto&p){return p.entry==i.entry;});});
                for(size_t i=0;i<listed.size();++i){
                    auto&p=listed[i];
                    bool loaded=std::any_of(importers.begin(),importers.end(),[&](auto&x){return x.entry==p.entry;});
                    if(p.manifest.empty()||!settings.enabledPlugins.contains(p.manifest)||loaded||(p.kind=="mono"&&!mmdModel))continue;
                    rme::gui::Action restore{rme::gui::ActionType::EnablePlugin,double(i)};restore.extra=p.manifest;injectedActions.push_back(restore);
                    std::cout<<"[settings] restore plugin="<<p.name<<std::endl;
                }
#endif
            }
        };
        // Records one undoable step around fn; a failed step records nothing.
        auto recordEdit=[&](const std::string&label,uint64_t merge,bool catalog,auto&&fn){
            if(!gui->created()||networkOptions.enabled||playing){fn();return;}
            auto sources=[&]{std::vector<std::string> all;if(catalog)for(auto&a:project().assets())all.push_back(a.source);return all;};
            rme::editor::Edit edit;edit.label=label;edit.merge=merge;edit.before=captureProject();auto registered=sources();
            fn();
            edit.after=captureProject();auto remaining=sources();
            for(auto&s:registered)if(std::find(remaining.begin(),remaining.end(),s)==remaining.end())edit.removedAssets.push_back(s);
            history.push(std::move(edit));
        };
        animeAutoKeyEdit=[&]{recordEdit("自动关键帧",0,false,[&]{keySelection(int(animeFrame));});};
        auto editLabel=[](rme::gui::ActionType type)->const char*{using A=rme::gui::ActionType;switch(type){
            case A::EditLight:return "光源";case A::ApplyMedium:return "光学介质";case A::ApplySpectrum:return "渲染光谱";case A::DeleteObjects:return "删除对象";
            case A::ApplyPlacement:return "变换";case A::LoadPrefab:return "实例化套装";case A::ImportAsset:case A::LoadAsset:return "放入素材";case A::AddPrimitive:return "添加基本体";case A::DropAsset:return "拖放素材";case A::DeleteAsset:return "移除资产";
            case A::ApplyMaterial:return "材质";case A::LoadMotion:return "载入动作";case A::PutKey:return "写入关键帧";case A::DeleteKey:return "删除关键帧";
            case A::ApplyParticles:return "粒子";case A::EnablePlugin:case A::DisablePlugin:return "模块启停";case A::ConfigureGameplay:return "游玩设置";default:return nullptr;}};
        auto stepHistory=[&](bool redo){
            if(networkOptions.enabled)throw std::runtime_error("请先退出联机会话，再撤销或重做");
            auto edit=redo?history.redo():history.undo();if(!edit)throw std::runtime_error(redo?"没有可重做的操作":"没有可撤销的操作");
            using S=rme::editor::Section;const auto label=edit->label;
            const auto&target=redo?edit->after:edit->before;auto before=rme::editor::sections(edit->before),after=rme::editor::sections(edit->after);
            auto changed=[&](S s){return before[size_t(s)]!=after[size_t(s)];};
            // Only the sections this edit touched change; the rest stays as it is now.
            auto doc=captureProject();const auto current=doc;
            for(size_t i=0;i<size_t(S::Count);++i)if(changed(S(i)))rme::editor::copySection(S(i),target,doc);
            auto slot=[](const rme::editor::ProjectDocument&d,const char*kind){for(auto&o:d.objects)if(o.kind==kind)return std::to_string(o.id)+(o.kind=="mmd"?o.source:"");return std::string{};};
            bool rebuild=slot(doc,"mmd")!=slot(current,"mmd")||slot(doc,"particles")!=slot(current,"particles")||doc.activeMotion!=current.activeMotion||doc.activePose!=current.activePose;
            if(rebuild){
#ifdef RME_HAS_MONO
                if(scriptPlugin&&scriptPlugin->busy())throw std::runtime_error("请等待插件编译结束，再撤销或重做");
#endif
                applyProject(doc,activeProjectFile);
            }else{
                std::unique_ptr<PlayCharacter> candidate;
                if(changed(S::Gameplay)&&!doc.character.empty()){candidate=std::make_unique<PlayCharacter>(*d,doc.character,runtimeShaderDirectory,rme::LocomotionClips{doc.locomotionClips[0],doc.locomotionClips[1],doc.locomotionClips[2]});candidate->setLodEnabled(lodEnabled);candidate->reset(characterPosition,characterYaw);}
                if(changed(S::Objects)){auto old=world.placements;try{world.placements.restore(doc.objects,doc.selection);world.syncPlacements();syncDynamicPlacement();}catch(...){world.placements=std::move(old);world.syncPlacements();throw;}}
#ifdef RME_HAS_PARTICLES
                if(changed(S::Particles)){auto&c=sparksOptions.config;c.floor=doc.particlePhysics[0];c.gravity=doc.particlePhysics[1];c.drag=doc.particlePhysics[2];c.bounce=doc.particlePhysics[3];c.friction=doc.particlePhysics[4];c.burst=doc.particlePhysics[5]!=0;c.capacity=doc.particleCapacity;c.seed=doc.particleSeed;c.rate=doc.particleRate;c.smoke=doc.particleSmoke;c.meshCollision=doc.particleMeshCollision;c.origin=emitterObjectId?world.placements.object(emitterObjectId).placement.position:doc.particleOrigin;if(sparks)rebuildSparks();}
#endif
                if(changed(S::Gameplay)){avgScript=doc.avgScript;avgEnabled=doc.avgEnabled;gui->avg(avgScript,avgEnabled);stackOptions=doc.stack;gui->stack(stackOptions);projectAudio=doc.audio;gui->audio(projectAudio);setMenus(doc.menuDesign);gui->menus(menuText);d->graphicsQueue().waitIdle();character=std::move(candidate);characterAsset=doc.character;gameAssembly=doc.gameplayAssembly;characterClips={doc.locomotionClips[0],doc.locomotionClips[1],doc.locomotionClips[2]};gui->gameplay(characterAsset,gameAssembly,doc.locomotionClips);}
                if(changed(S::Motion)){restoreBones();motionClip=doc.clip;motionTime=std::min(motionTime,motionClip.duration);applyClip();
#ifdef RME_HAS_MMD
                    if(mmdModel)mmdModel->seek(float(motionTime));
#endif
                }
                if(changed(S::Lighting)){world.setLights(doc.lighting);gui->lighting(doc.lighting);scenery=doc.scenery;applyScenery();}
                if(changed(S::Medium)){d->graphicsQueue().waitIdle();mediumState=doc.medium;gui->medium(mediumState);volumeRenderer.reset();volumeTarget=0;}
                if(changed(S::Spectrum)){spectrumState=doc.spectrum;gui->spectrum(spectrumState);}
            }
            if(changed(S::Anime)&&animeMode&&!doc.animeTimeline.empty()){timeline=rme::anime::parseTimeline(doc.animeTimeline);animePlaying=false;animeShown=-1;applyAnimeStyle();animeSeek(std::min(animeFrame,double(timeline.frames-1)));publishTimeline();}
            for(auto&source:edit->removedAssets)try{
                if(!redo)project().import(source);
                else for(auto&a:project().assets())if(a.source==source){project().removeAsset(a.record);break;}
            }catch(const std::exception&e){std::cerr<<"[asset-catalog] "<<e.what()<<std::endl;}
            if(redo)history.redone();else history.undone();
            spectrumEdited=-1;projectDirty=true;refreshEditor();
            gui->feedback((redo?"已重做：":"已撤销：")+label);
            std::cout<<"[edit-history] "<<(redo?"redo=":"undo=")<<label<<" objects="<<world.placements.objects().size()<<std::endl;
        };
        auto projectAction=[&](const rme::gui::Action&action){using A=rme::gui::ActionType;
            if(action.type==A::SaveProject)saveEditorProject(action.text);
            else if(action.type==A::NewProject){
                if(playing||networkOptions.enabled)throw std::runtime_error("请先停止游玩并退出联机，再新建项目");
                if(!allowProjectChange())return true;
                rme::editor::createStudioProject(action.text,RME_SAMPLE_CHARACTER);openEditorProject(action.text,true);
            }
            else if(action.type==A::OpenProject)openEditorProject(action.text);
            else if(action.type==A::RegisterProject){if(animeMode){rme::gui::registerProjectFiles(true);gui->feedback("已登记 .raeproj 打开方式；已有默认应用时请在 Windows 选择 RollingAnime。");}else{rme::gui::registerProjectFiles();gui->feedback("已登记 .rmeproj 打开方式；已有默认应用时请在 Windows 选择 RME。");}}
            else if(action.type==A::CloseEditor){if(allowProjectChange()){quit=true;
                if(useSettings){auto l=gui->layout();settings.window=l.window;settings.maximized=l.maximized;settings.panelsCollapsed=l.panelsCollapsed;settings.panel=l.panel;settings.collapsedGroups=l.collapsedGroups;settings.language=l.language==1?"en":l.language==2?"ja":"zh";
                    settings.backend=backend==Backend::D3D12?"d3d12":"vulkan";if(!activeProjectFile.empty())settings.lastProject=activeProjectFile;saveSettings();std::cout<<"[settings] saved="<<rme::editor::EngineSettings::file()<<std::endl;}}}
            else return false;return true;
        };
        if(!startupProjectFile.empty())openEditorProject(startupProjectFile);
        gui->avg(avgScript,avgEnabled);
        try{setMenus(menuText);}catch(const std::exception&e){std::cerr<<"[menu] "<<e.what()<<std::endl;menus={};}gui->menus(menuText);
        // The window carries the game's own name when its title screen has one.
        if(gameWindow&&menus.title.enabled&&!menus.title.title.empty()){windowTitle=std::filesystem::u8path(menus.title.title).wstring();SetWindowTextW(hwnd,windowTitle.c_str());}

        auto isImage=[](const std::string&path){auto e=lower(rme::editor::utf8(std::filesystem::u8path(path).extension()));return e==".png"||e==".jpg"||e==".jpeg"||e==".dds";};
        // Primitives written before texture coordinates existed are refreshed, unless the user edited them.
        auto upgradePrimitive=[&](const std::string&source){
            for(size_t i=0;i<rme::editor::primitiveNames.size();++i){
                if(source!=project().path(std::string("Assets/Primitives/")+rme::editor::primitiveNames[i].file+".obj"))continue;
                std::ifstream input(std::filesystem::u8path(source),std::ios::binary);std::string text((std::istreambuf_iterator<char>(input)),{});input.close();
                if(text==rme::editor::primitiveObj(i,false)&&rme::writeTextAtomically(source,rme::editor::primitiveObj(i)))world.forgetSource(source);
                return;
            }
        };
        // Nearest free grid spot around the origin, so new objects stay on the floor and apart.
        auto placeFree=[&](uint64_t id,const std::string&name){
            std::vector<rme::AABB> taken;for(auto&o:world.placements.objects())if(o.id!=id)taken.push_back(rme::editor::worldBounds(o));
            if(character)taken.push_back({characterPosition-rme::Vec3{.6f,0,.6f},characterPosition+rme::Vec3{.6f,2,.6f}});
            auto o=world.placements.object(id);o.name=name;auto b=rme::editor::worldBounds(o);
            std::vector<rme::Vec3> spots;for(int gx=-8;gx<=8;++gx)for(int gz=-8;gz<=8;++gz)spots.push_back({gx*2.5f,0,gz*2.5f});std::stable_sort(spots.begin(),spots.end(),[](auto&l,auto&r){return l.x*l.x+l.z*l.z<r.x*r.x+r.z*r.z;});
            auto free=std::find_if(spots.begin(),spots.end(),[&](auto&at){return std::none_of(taken.begin(),taken.end(),[&](auto&t){return b.mn.x+at.x<t.mx.x+.1f&&b.mx.x+at.x>t.mn.x-.1f&&b.mn.z+at.z<t.mx.z+.1f&&b.mx.z+at.z>t.mn.z-.1f;});});
            if(free!=spots.end())o.placement.position=o.placement.position+*free;
            world.placements.replace(id,o);world.syncPlacements();orbit.follow({o.placement.position.x,1,o.placement.position.z});
        };
        // Texture the selected models, or stand the picture up as a board when none is selected.
        auto placeImage=[&](const std::string&incoming,std::optional<uint64_t> onto={},std::optional<rme::Vec3> at={}){
            const auto path=rme::editor::utf8(std::filesystem::absolute(std::filesystem::u8path(incoming)).lexically_normal());
            auto image=rme::editor::loadTexture(path);if(image.width<=0||image.height<=0)throw std::runtime_error("图片尺寸无效");
            std::vector<uint64_t> targets;if(onto)targets={*onto};else if(!at)for(auto id:world.placements.selected())if(world.placements.object(id).kind=="model")targets.push_back(id);
            const bool board=targets.empty();auto before=world.placements;
            try{
                if(board){
                    float aspect=std::clamp(float(image.width)/image.height,.05f,20.f);auto file=project().path("Assets/Primitives/ImageBoard_"+std::to_string(int(std::lround(aspect*1000)))+".obj");
                    std::filesystem::create_directories(std::filesystem::u8path(file).parent_path());
                    if(!std::filesystem::exists(std::filesystem::u8path(file))&&!rme::writeTextAtomically(file,rme::editor::primitiveObj(0,true,aspect)))throw std::runtime_error("无法写入图片板");
                    loadEditorAsset(file);targets={world.placements.selected().at(0)};
                }
                for(auto id:targets){upgradePrimitive(world.placements.object(id).source);auto o=world.placements.object(id);auto m=o.material.value_or(rme::editor::Material{});m.texture=path;m.validate();o.material=m;world.placements.replace(id,o);}
                world.syncPlacements();
                auto name=rme::editor::utf8(std::filesystem::u8path(path).stem());
                if(board&&at){auto o=world.placements.object(targets[0]);o.name=name;world.placements.replace(o.id,o);world.placements.placeSelection(*at,placementSnap);world.syncPlacements();}
                else if(board)placeFree(targets[0],name);
                if(onto)world.placements.select(targets);
            }catch(...){world.placements=std::move(before);world.syncPlacements();refreshEditor();throw;}
            gui->material(*world.placements.object(targets[0]).material);project().import(path);refreshEditor();
            editMessage=board?"已放置图片板":"已把图片贴到 "+std::to_string(targets.size())+" 个模型";
            std::cout<<"[editor-image] "<<(board?"board ":"applied ")<<image.width<<'x'<<image.height<<" targets="<<targets.size()<<std::endl;
        };
        // What lies under a viewport position, for dragged assets.
        struct DropPoint{std::optional<uint64_t> object;std::optional<rme::Vec3> ground;};
        auto dropPoint=[&](double u,double v){
            RECT view{};GetClientRect(hwnd,&view);auto state=orbit.state();auto camera=viewCamera(float(std::max(1L,view.right))/std::max(1L,view.bottom));
            auto ray=rme::editor::viewRay(camera,float(u),float(v));DropPoint out;out.object=world.placements.pick(ray);float t=0;if(rme::rayVsGround(ray,placementPlane,t)&&t<300)out.ground=ray.origin+ray.dir*t;return out;
        };
        auto assetKind=[&](const std::string&path){
            auto e=lower(rme::editor::utf8(std::filesystem::u8path(path).extension()));
            if(isImage(path))return 1;if(e==".mtl"||e==".rmemat")return 2;
            if(e==".obj"||e==".fbx"||e==".unity"||e==".prefab"||e==".dff"||e==".ini"||e==".buf"||e==".ib"||e==".gltf"||e==".glb"||e==".vrm"||e==".pmx"||e==".pmd"||e==".rmeprefab")return 3;
            return 0;
        };
        auto isModelObject=[&](const DropPoint&p){return p.object&&world.placements.object(*p.object).kind=="model";};
        auto dragHint=[&](const rme::gui::Action&action)->std::string{
            auto p=dropPoint(action.value,action.second);auto kind=assetKind(action.text);
            if(kind==1||kind==2){if(isModelObject(p))return "松开：应用到「"+world.placements.object(*p.object).name+"」";if(p.object)return "MMD 与粒子不支持替换材质";return kind==2?"请拖到模型上":p.ground?"松开：在此放置图片板":"松开：放置图片板";}
            if(kind==3)return p.ground?"松开：在此放置":"松开：放到最近的空位";
            return "松开：使用此素材";
        };
        auto dropAsset=[&](const rme::gui::Action&action){
            auto p=dropPoint(action.value,action.second);auto kind=assetKind(action.text);auto camera=orbit.state();
            if((kind==1||kind==2)&&p.object&&!isModelObject(p))throw std::runtime_error("MMD 与粒子不支持替换材质");
            if(kind==1){if(isModelObject(p))placeImage(action.text,p.object);else if(p.ground)placeImage(action.text,{},p.ground);else{world.placements.select({});placeImage(action.text);}}
            else if(kind==2){
                if(!isModelObject(p))throw std::runtime_error("请把材质拖到模型上");
                auto m=rme::editor::readMaterial(action.text);auto before=world.placements;
                try{upgradePrimitive(world.placements.object(*p.object).source);world.placements.select(std::span(&*p.object,1));world.material(m);}catch(...){world.placements=std::move(before);world.syncPlacements();throw;}
                gui->material(m);refreshEditor();editMessage="已替换「"+world.placements.object(*p.object).name+"」的材质";
            }
            else if(kind==3){
                if(lower(rme::editor::utf8(std::filesystem::u8path(action.text).extension()))==".rmeprefab"){rme::editor::Placement where;if(p.ground)where.position=*p.ground;loadPrefab(action.text,where);}
                else{
                    upgradePrimitive(action.text);
                    controllerLoaded=false;loadEditorAsset(action.text);
                    if(controllerLoaded){refreshEditor();return true;}   // a controller adds nothing to place
                    auto id=world.placements.selected().at(0);
                    if(p.ground){world.placements.placeSelection(*p.ground,placementSnap);world.syncPlacements();syncDynamicPlacement();}
                    else if(world.placements.object(id).kind=="model")placeFree(id,world.placements.object(id).name);
                }
                refreshEditor();editMessage="已放置："+rme::editor::utf8(std::filesystem::u8path(action.text).filename());
            }
            else loadEditorAsset(action.text);
            // Dropping already shows where things go; keep the view still.
            if(p.ground||p.object)orbit.set(camera);
            std::cout<<"[editor-drop] kind="<<kind<<" object="<<(p.object?*p.object:0);if(p.ground)std::cout<<" at="<<p.ground->x<<','<<p.ground->z;std::cout<<std::endl;
        };
        auto editorAction=[&](const rme::gui::Action&action){
            using A=rme::gui::ActionType;
            if(action.type==A::EditLight){auto next=world.lights;if(action.text=="point"||action.text=="sun"){rme::rs::Light l;l.directional=action.text=="sun";if(l.directional)l.intensity=2;next.lights.push_back(l);}else {if(action.value<0||size_t(action.value)>=next.lights.size())throw std::invalid_argument("请先选择光源");auto i=size_t(action.value);if(action.text=="remove")next.lights.erase(next.lights.begin()+i);else {auto&l=next.lights[i];auto&v=action.values;l.enabled=action.second!=0;l.position={float(v.at(0)),float(v.at(1)),float(v.at(2))};l.direction={float(v.at(3)),float(v.at(4)),float(v.at(5))};for(unsigned j=0;j<3;++j)l.color[j]=float(v.at(6+j));l.intensity=float(v.at(9));l.range=float(v.at(10));next.ambient=float(v.at(11));}}next.validate();world.setLights(next);gui->lighting(next);projectDirty=true;std::cout<<"[lighting] lights="<<next.lights.size()<<" ambient="<<next.ambient<<std::endl;return true;}
            if(action.type==A::ApplyMedium){auto next=mediumState;next.enabled=action.value!=0;auto&v=action.values;next.density=float(v.at(0));next.ior=float(v.at(1));next.scattering=float(v.at(2));next.anisotropy=float(v.at(3));next.kernel=float(v.at(4));next.coupling=float(v.at(5));next.roughness=float(v.at(6));for(unsigned j=0;j<3;++j)next.absorption[j]=float(v.at(7+j));if(v.at(10)!=std::floor(v.at(10)))throw std::invalid_argument("步数须为整数");next.steps=uint32_t(v.at(10));if(next.enabled){if(world.placements.selected().size()!=1)throw std::invalid_argument("请只选择一个模型作为介质");auto&o=world.placements.object(world.placements.selected()[0]);if(o.kind!="model"&&o.kind!="mmd")throw std::invalid_argument("介质目标须为静态网格或 MMD");next.target=o.id;}next.validate();mediumState=next;gui->medium(next);projectDirty=true;std::cout<<"[medium] enabled="<<next.enabled<<" target="<<next.target<<" ior="<<next.ior<<" coupling="<<next.coupling<<std::endl;return true;}
            if(action.type==A::ApplySpectrum){
                if(action.values.size()!=20)throw std::invalid_argument("无效光谱参数");
                auto &v=action.values;rme::rs::State next;next.enabled=action.value!=0;next.mode=uint32_t(v[0]);next.blend=float(v[1]);next.exposure=float(v[2]);next.saturation=float(v[3]);next.contrast=float(v[4]);next.levels=float(v[5]);next.edge=float(v[6]);next.paletteMix=float(v[7]);
                for(unsigned i=0;i<3;++i)for(unsigned j=0;j<3;++j)next.palette[i*3+j]=float(v[8+i*4+j]);
                next.validate();spectrumState=next;projectDirty=true;gui->spectrum(next);std::cout<<"[spectrum] enabled="<<next.enabled<<" mode="<<next.mode<<" blend="<<next.blend<<" palette="<<next.paletteMix<<std::endl;return true;
            }
            if(placementAction(action))return true;
            if(action.type==A::RefreshProject)refreshEditor();
            else if(action.type==A::DeleteAsset){
                auto assets=project().assets();auto selected=std::find_if(assets.begin(),assets.end(),[&](auto&a){return a.record==action.extra&&a.source==action.text;});
                if(selected==assets.end())throw std::invalid_argument("资源列表已变，请刷新后重试");
                std::vector<uint64_t> ids;if(action.value!=0)for(auto&o:world.placements.objects())if(o.source==selected->source)ids.push_back(o.id);
                // Validate/removal of registration is independent of whether its source still exists.
                // Roll back the catalog if a scene resource cannot be released.
                std::ifstream recordInput(std::filesystem::u8path(selected->record),std::ios::binary);std::string recordText((std::istreambuf_iterator<char>(recordInput)),{});if(!recordInput)throw std::runtime_error("无法读取资源登记");recordInput.close();
                project().removeAsset(selected->record);
                try{removeSceneObjects(ids);}catch(...){rme::writeTextAtomically(selected->record,recordText);refreshEditor();throw;}
                if(action.value!=0&&selected->source==characterAsset){d->graphicsQueue().waitIdle();character.reset();characterAsset.clear();gui->gameplay(characterAsset,gameAssembly,{characterClips.idle,characterClips.walk,characterClips.run});}
                refreshEditor();
                std::cout<<"[editor-delete] asset="<<selected->source<<" instances="<<ids.size()<<" source_preserved=1"<<std::endl;
            }
            else if(action.type==A::DropAsset)dropAsset(action);
            else if(action.type==A::LoadAsset&&isImage(action.text))placeImage(action.text);
            else if(action.type==A::ImportAsset||action.type==A::LoadAsset){loadEditorAsset(action.text);if(isImage(action.text))editMessage="图片已登记。选中模型后点「放入场景」可贴图；不选模型则放置图片板";}
            else if(action.type==A::AddPrimitive){
                auto type=size_t(action.value);auto text=rme::editor::primitiveObj(type);auto&info=rme::editor::primitiveNames[type];
                // Primitives are ordinary project assets; an existing (possibly edited) file is reused.
                auto file=project().path(std::string("Assets/Primitives/")+info.file+".obj");std::filesystem::create_directories(std::filesystem::u8path(file).parent_path());
                if(!std::filesystem::exists(std::filesystem::u8path(file))&&!rme::writeTextAtomically(file,text))throw std::runtime_error("无法写入基本体文件");
                upgradePrimitive(file);auto before=world.placements;uint64_t id=0;
                try{loadEditorAsset(file);id=world.placements.selected().at(0);placeFree(id,info.label);}catch(...){world.placements=std::move(before);world.syncPlacements();throw;}
                refreshEditor();std::cout<<"[editor-primitive] "<<info.file<<" at="<<world.placements.object(id).placement.position.x<<','<<world.placements.object(id).placement.position.z<<std::endl;
            }
            else if(action.type==A::ApplyMaterial||action.type==A::SaveMaterial){
                rme::editor::Material m;for(unsigned i=0;i<4;++i)m.color[i]=float(action.values.at(i));m.metallic=float(action.values.at(4));m.roughness=float(action.values.at(5));m.texture=action.text;m.validate();
                if(action.type==A::ApplyMaterial){world.material(m);std::cout<<"[editor-material] applied metallic="<<m.metallic<<std::endl;}
                else {auto path=project().path(action.extra);rme::editor::saveMaterial(path,m);project().import(path);refreshEditor();std::cout<<"[editor-material] saved="<<path<<std::endl;}
            }
            else if(action.type==A::LoadMotion)loadEditorMotion(action.text);
            else if(action.type==A::PlayMotion)motionPlaying=!motionPlaying;
            else if(action.type==A::SeekMotion){
#ifdef RME_HAS_MMD
                if(!mmdModel)throw std::runtime_error("请先加载 MMD 模型");
                if(!std::isfinite(action.value)||action.value<0||action.value>motionClip.duration)throw std::invalid_argument("定位时间超出动作时长");
                motionPlaying=false;motionTime=action.value;applyClip();mmdModel->seek(float(motionTime));std::cout<<"[editor-motion] seek="<<motionTime<<std::endl;
#else
                throw std::runtime_error("此构建未启用 MMD");
#endif
            }
            else if(action.type==A::PutKey||action.type==A::DeleteKey){
#ifdef RME_HAS_MMD
                if(!mmdModel||action.second<0||action.second>=mmdModel->statistics().bones)throw std::invalid_argument("请先选择有效骨骼");
                auto clip=motionClip;clip.duration=action.values.at(3);
                if(action.type==A::PutKey)clip.put({action.value,unsigned(action.second),{float(action.values[0]),float(action.values[1]),float(action.values[2])}});
                else {clip.erase(action.value,unsigned(action.second));clip.validate();}
                restoreBones();motionClip=std::move(clip);motionTime=std::min(action.value,motionClip.duration);motionPlaying=false;applyClip();mmdModel->seek(float(motionTime));refreshEditor();
                std::cout<<"[editor-motion] keys="<<motionClip.keys.size()<<std::endl;
#else
                throw std::runtime_error("此构建未启用 MMD");
#endif
            }
            else if(action.type==A::SaveMotion){auto clip=motionClip;clip.duration=action.value;clip.validate();auto path=project().path(action.text);rme::editor::saveClip(path,clip);motionClip=std::move(clip);project().import(path);refreshEditor();std::cout<<"[editor-motion] saved="<<path<<std::endl;}
            else if(action.type==A::ApplyParticles){
#ifdef RME_HAS_PARTICLES
                auto config=sparksOptions.config;config.rate=uint32_t(action.values.at(0));config.gravity=float(action.values.at(1));config.bounce=float(action.values.at(2));config.origin={float(action.values.at(3)),float(action.values.at(4)),float(action.values.at(5))};config.smoke=action.values.at(6)!=0;config.validate();sparksOptions.config=config;sparksOptions.enabled=action.value!=0;rebuildSparks();
#else
                throw std::runtime_error("此构建未启用 GPU 粒子");
#endif
            }
            else if(action.type==A::ResetParticles){
#ifdef RME_HAS_PARTICLES
                if(sparks){d->graphicsQueue().waitIdle();sparks->reset();std::cout<<"[editor-particles] reset"<<std::endl;}
#endif
            }
            else if(action.type==A::EnablePlugin||action.type==A::DisablePlugin){
                auto plugins=allPlugins();auto index=size_t(action.value);if(index>=plugins.size())throw std::invalid_argument("插件列表已变，请刷新");auto& plugin=plugins[index];bool enable=action.type==A::EnablePlugin;
                if(!action.extra.empty()&&action.extra!=pluginKey(plugin))throw std::invalid_argument("插件列表已变，未恢复 "+action.extra);
                if(plugin.kind=="particles"){
#ifdef RME_HAS_PARTICLES
                    sparksOptions.enabled=enable;rebuildSparks();
#else
                    throw std::runtime_error("粒子模块不可用");
#endif
                }
                else if(plugin.kind=="importer"){
#ifdef RME_HAS_MONO
                    std::erase_if(importers,[&](auto&i){return i.entry==plugin.entry;});
                    if(enable){
                        auto entry=plugin.entry;
                        if(lower(rme::editor::utf8(std::filesystem::u8path(entry).extension()))==".cs")
                            entry=rme::script::MonoHost::compile(entry,rme::editor::utf8(std::filesystem::u8path(plugin.manifest).parent_path()/L".build"/std::filesystem::u8path(plugin.name)));
                        Importer importer{plugin.name,plugin.entry,std::make_unique<rme::script::MonoHost>(entry),{}};
                        std::istringstream list(importer.host->extensions());std::string e;
                        while(std::getline(list,e,';'))if(!e.empty())importer.extensions.push_back(lower(e[0]=='.'?e:"."+e));
                        if(importer.extensions.empty())throw std::runtime_error("导入插件没有声明扩展名");
                        std::cout<<"[editor-plugin] importer="<<plugin.name<<" extensions="<<importer.host->extensions()<<std::endl;
                        importers.push_back(std::move(importer));
                    }
#else
                    throw std::runtime_error("此构建没有 Mono，无法运行导入插件");
#endif
                }
                else if(plugin.kind=="editor"){
#ifdef RME_HAS_MONO
                    if(!mmdModel)throw std::runtime_error("请先导入 MMD 模型作为脚本目标");scriptEditor->show(enable);
#else
                    throw std::runtime_error("Mono 模块不可用");
#endif
                }
                else {
#ifdef RME_HAS_MONO
                    if(enable){if(!mmdModel)throw std::runtime_error("插件需要 MMD 模型目标");if(scriptPlugin&&scriptPlugin->busy())throw std::runtime_error("请等待当前插件编译结束");auto session=std::make_unique<rme::script::ScriptSession>(*mmdModel);if(lower(rme::editor::utf8(std::filesystem::u8path(plugin.entry).extension()))==".dll")session->loadAssembly(plugin.entry);else {std::ifstream f(std::filesystem::u8path(plugin.entry),std::ios::binary);std::string source((std::istreambuf_iterator<char>(f)),{});if(!f||source.empty())throw std::runtime_error("插件源码读取失败");if(!session->compile(source))throw std::runtime_error(session->diagnostics());}scriptPlugin=std::move(session);activePlugin=plugin.entry;}
                    else {if(activePlugin==plugin.entry){scriptPlugin.reset();activePlugin.clear();}}
#else
                    throw std::runtime_error("Mono 模块不可用");
#endif
                }
                pluginState=plugin.name+(enable?" 已启用":" 已停用");std::cout<<"[editor-plugin] name="<<plugin.name<<" enabled="<<enable<<std::endl;
                if(!plugin.manifest.empty()){if(enable)settings.enabledPlugins.insert(pluginKey(plugin));else settings.enabledPlugins.erase(pluginKey(plugin));saveSettings();refreshEditor();}
            }
            else if(action.type==A::RemovePlugin){
                namespace fs=std::filesystem;auto plugins=allPlugins();auto index=size_t(action.value);
                if(index>=plugins.size())throw std::invalid_argument("插件列表已变，请刷新");auto plugin=plugins[index];
                if(plugin.manifest.empty())throw std::invalid_argument("内置模块不能移除");
#ifdef RME_HAS_MONO
                std::erase_if(importers,[&](auto&i){return i.entry==plugin.entry;});
                if(activePlugin==plugin.entry){if(scriptPlugin&&scriptPlugin->busy())throw std::runtime_error("请等待当前插件编译结束");scriptPlugin.reset();activePlugin.clear();}
#endif
                auto root=fs::weakly_canonical(fs::u8path(plugin.manifest).parent_path());
                auto inside=[&](const fs::path&p){auto rel=fs::weakly_canonical(p).lexically_relative(root);return !rel.empty()&&*rel.begin()!=fs::path("..")&&rel!=fs::path(".");};
                auto manifest=fs::u8path(plugin.manifest),entry=fs::u8path(plugin.entry);
                if(!inside(manifest)||!inside(entry))throw std::runtime_error("插件不在项目 Plugins 文件夹内，未删除任何文件");
                // The entry's own folder (Plugins/<name>/) goes with it; an entry lying directly in Plugins/ goes alone.
                auto folder=entry.parent_path();bool ownFolder=fs::weakly_canonical(folder)!=root;
                std::error_code ec;fs::remove(manifest,ec);if(ec)throw std::runtime_error("无法删除插件清单："+ec.message());
                if(ownFolder)fs::remove_all(folder,ec);else fs::remove(entry,ec);
                std::string leftover=ec?"（插件文件仍被占用，重启 Studio 后可手动删除 "+rme::editor::utf8(ownFolder?folder:entry)+"）":"";
                std::error_code ignored;fs::remove_all(root/L".build"/fs::u8path(plugin.name),ignored);
                settings.enabledPlugins.erase(pluginKey(plugin));saveSettings();
                pluginState=plugin.name+" 已移除"+leftover;std::cout<<"[editor-plugin] removed="<<plugin.name<<(ec?" locked=1":"")<<std::endl;
                editMessage=pluginState;refreshEditor();
            }
            else if(action.type==A::InstallPlugin){
                namespace fs=std::filesystem;auto source=fs::weakly_canonical(fs::absolute(fs::u8path(action.text)));if(!fs::is_regular_file(source))throw std::invalid_argument("插件文件不存在");
                auto extension=lower(rme::editor::utf8(source.extension()));std::string name=rme::editor::utf8(source.stem());fs::path entry=source;
                if(extension==".rmeplugin"){std::ifstream f(source);std::string k,value,kind;while(f>>k){f>>std::quoted(value);if(k=="entry")entry=source.parent_path()/fs::u8path(value);else if(k=="name")name=value;else if(k=="kind")kind=value;}if(kind!="mono"&&kind!="importer")throw std::invalid_argument("外部插件支持 kind mono 或 importer");}
                else if(extension!=".cs")throw std::invalid_argument("插件安装支持 .cs 或 .rmeplugin");
                auto e=lower(rme::editor::utf8(entry.extension()));if((e!=".cs"&&e!=".dll")||!fs::is_regular_file(entry))throw std::invalid_argument("无效插件入口");
                auto pluginRoot=useSettings?fs::u8path(rme::editor::EngineSettings::pluginFolder()):fs::u8path(project().path("Plugins"));
                auto folder=pluginRoot/source.stem();if(fs::exists(folder)||fs::exists(folder.parent_path()/(source.stem().wstring()+L".rmeplugin")))throw std::invalid_argument("同名插件已经安装");fs::create_directories(folder);
                fs::copy_file(entry,folder/entry.filename());std::string kind="mono";if(extension==".rmeplugin"){std::ifstream f(source);std::string k,value;while(f>>k>>std::quoted(value))if(k=="kind")kind=value;}else if(extension==".cs"&&rme::editor::isImporterSource(rme::editor::utf8(entry)))kind="importer";std::ostringstream manifest;manifest<<"name "<<std::quoted(name)<<"\nkind "<<kind<<"\nentry "<<std::quoted(rme::editor::utf8(folder.filename()/entry.filename()))<<'\n';
                if(!rme::writeTextAtomically(rme::editor::utf8(folder.parent_path()/(source.stem().wstring()+L".rmeplugin")),manifest.str()))throw std::runtime_error("插件清单保存失败");
                refreshEditor();std::cout<<"[editor-plugin] installed="<<name<<" folder="<<rme::editor::utf8(pluginRoot)<<std::endl;
            }
            else return false;
            return true;
        };

        rme::runtime::World runtimeWorld;
        std::map<uint64_t,rme::AABB> physicsObjects;
        auto syncPhysicsObjects=[&](){
#ifdef RME_HAS_PHYSICS
            if(!physics)return;std::set<uint64_t> live;for(auto&o:world.placements.objects())if(o.kind=="model"){live.insert(o.id);auto bounds=rme::editor::worldBounds(o);auto prior=physicsObjects.find(o.id);bool same=prior!=physicsObjects.end()&&prior->second.mn.x==bounds.mn.x&&prior->second.mn.y==bounds.mn.y&&prior->second.mn.z==bounds.mn.z&&prior->second.mx.x==bounds.mx.x&&prior->second.mx.y==bounds.mx.y&&prior->second.mx.z==bounds.mx.z;if(same)continue;auto id=(uint64_t(1)<<63)|o.id;physics->remove(id);auto extent=(bounds.mx-bounds.mn)*.5f;if(extent.x>0&&extent.y>0&&extent.z>0)physics->addBox({id,(bounds.mn+bounds.mx)*.5f,extent});physicsObjects[o.id]=bounds;}
            for(auto i=physicsObjects.begin();i!=physicsObjects.end();)if(!live.contains(i->first)){physics->remove((uint64_t(1)<<63)|i->first);i=physicsObjects.erase(i);}else ++i;
#endif
        };
        auto sessionSnapshot=[&](){rme::runtime::SessionState state;state.scene=absoluteUtf8(scene);state.sceneSignature=rme::runtime::sessionSourceSignature(scene);state.character=characterAsset;state.project=activeProjectFile;state.player=characterPosition;state.yaw=characterYaw;state.worldTime=worldClock.seconds();for(auto&o:world.placements.objects())if(o.kind=="model")state.objects.push_back({o.id,o.placement.position,o.placement.yaw});return state;};
        auto restoreSession=[&](const rme::runtime::SessionState&state){state.validate();if(absoluteUtf8(scene)!=state.scene||characterAsset!=state.character||state.sceneSignature!=rme::runtime::sessionSourceSignature(scene))throw std::invalid_argument("saved session belongs to another scene version or character");auto candidate=world.placements;std::set<uint64_t> ids;for(auto&s:state.objects){auto o=candidate.object(s.id);if(o.kind!="model")throw std::invalid_argument("invalid saved object kind");o.placement.position=s.position;o.placement.yaw=s.yaw;candidate.replace(s.id,o);ids.insert(s.id);}std::vector<uint64_t> removed;for(auto&o:candidate.objects())if(o.kind=="model"&&!ids.contains(o.id))removed.push_back(o.id);for(auto id:removed)candidate.remove(id);auto previous=world.placements;world.placements=std::move(candidate);try{world.syncPlacements();}catch(...){world.placements=std::move(previous);world.syncPlacements();throw;}characterPosition=state.player;characterYaw=state.yaw;locomotionVelocity={};worldClock.adopt(state.worldTime);
#ifdef RME_HAS_PHYSICS
            if(physics)physics->position(UINT64_MAX,characterPosition);
#endif
            syncPhysicsObjects();};
        // How play began, before any saved game: what returning to the title goes back to.
        rme::editor::PlacementScene playStart=world.placements;double playStartTime=worldClock.seconds();auto playStartCamera=orbit.state();
        if(resumed)restoreSession(*resumed);
        rme::script::GameplayApi gameplayApi;
        gameplayApi.playSound=[&](const rme::script::SoundRequest&request){rme::SpatialSound settings;settings.position=request.position;settings.volume=request.volume;auto voice=audio().playSpatialFile(request.path,settings);if(voice)std::cout<<"[game-audio] voice="<<voice<<" source="<<request.path<<std::endl;return voice!=0;};
        gameplayApi.objects=[&](){std::vector<uint64_t> ids;for(auto&o:world.placements.objects())if(o.kind=="model")ids.push_back(o.id);return ids;};
        gameplayApi.position=[&](uint64_t id)->std::optional<rme::Vec3>{for(auto&o:world.placements.objects())if(o.id==id&&o.kind=="model")return o.placement.position;return {};};
        gameplayApi.apply=[&](std::span<const rme::script::SceneCommand>commands){auto candidate=world.placements;for(auto&command:commands){auto object=candidate.object(command.id);if(object.kind!="model")throw std::invalid_argument("script object kind");if(command.kind==rme::script::SceneCommand::Kind::Destroy)candidate.remove(command.id);else {object.placement.position=command.position;candidate.replace(command.id,object);}}auto previous=world.placements;world.placements=std::move(candidate);try{world.syncPlacements();}catch(...){world.placements=std::move(previous);world.syncPlacements();throw;}syncPhysicsObjects();if(!playing)projectDirty=true;};
        gameplayApi.player=[&]()->std::optional<rme::Vec3>{if(playing&&character)return characterPosition;return {};};
        gameplayApi.movePlayer=[&](rme::Vec3 to){characterPosition=to;locomotionVelocity={};routeAt=0;
#ifdef RME_HAS_PHYSICS
            if(physics)physics->position(UINT64_MAX,to);
#endif
        };
        // Text a gameplay script shows over the game (SceneNative.ShowText).
        std::string hudStatus,hudBanner;uint64_t hudRevision=0;
        gameplayApi.showText=[&](const std::string&status,const std::string&banner){if(status==hudStatus&&banner==hudBanner)return;hudStatus=status;hudBanner=banner;++hudRevision;};
        gameplayApi.raycast=[&](rme::Vec3 from,rme::Vec3 to)->std::optional<rme::script::SceneHit>{
#ifdef RME_HAS_PHYSICS
            if(physics)if(auto hit=physics->raycast(from,to)){auto id=(hit->id&(uint64_t(1)<<63))&&hit->id!=UINT64_MAX?hit->id&~(uint64_t(1)<<63):0;return rme::script::SceneHit{id,hit->position,hit->normal,hit->fraction};}
#endif
            return {};};
#ifdef RME_HAS_MONO
        std::unique_ptr<rme::script::MonoHost> gameScript;if(playing&&!gameAssembly.empty())gameScript=std::make_unique<rme::script::MonoHost>(gameplayApi,gameAssembly);
#else
        if(!gameAssembly.empty())throw std::runtime_error("this build has no Mono gameplay host");
#endif
        bool paused=false;double resumeScale=worldClock.scale();
        std::string quickSave=saveGame.empty()?(loadGame.empty()?absoluteUtf8("../out/session.rmegame"):loadGame):saveGame;
        auto configureGameplay=[&](const rme::gui::Action&action){
            if(playing)throw std::runtime_error("请先停止游玩，再修改角色配置");
            auto asset=!action.text.empty()?rme::editor::resolveModelPath(absoluteUtf8(action.text)):std::string{};asset=action.text.empty()?rme::editor::utf8(packaged?executableRoot/L"content/assets/robot.glb":std::filesystem::path(RME_SAMPLE_CHARACTER)):absoluteUtf8(action.text);
            auto assembly=action.extra.empty()?std::string{}:absoluteUtf8(action.extra);
            if(!assembly.empty()&&!std::filesystem::is_regular_file(std::filesystem::u8path(assembly)))throw std::invalid_argument("Gameplay 程序集不存在");
            // Replacing the figure from the asset list has no clip numbers; derive them from the model.
            auto clips=action.values.empty()?PlayCharacter::suggestClips(asset):rme::LocomotionClips{int(action.values.at(0)),int(action.values.at(1)),int(action.values.at(2))};
            auto candidate=std::make_unique<PlayCharacter>(*d,asset,runtimeShaderDirectory,clips);candidate->setLodEnabled(lodEnabled);candidate->reset(characterPosition,characterYaw);
            bool changed=asset!=characterAsset||assembly!=gameAssembly||clips.idle!=characterClips.idle||clips.walk!=characterClips.walk||clips.run!=characterClips.run;
            character=std::move(candidate);characterAsset=asset;gameAssembly=assembly;characterClips=clips;
            gui->gameplay(characterAsset,gameAssembly,{clips.idle,clips.walk,clips.run});projectDirty=projectDirty||changed;
            std::cout<<"[studio-play] configured character="<<characterAsset<<std::endl;
        };
        size_t storyLines=0;bool storyChoosing=false;
        auto startStory=[&]{
            story.reset();avgHover=-1;
            if(!avgEnabled||avgScript.empty())return;
            story=std::make_unique<rme::avg::Runner>(rme::avg::Script::load(avgScript));
            std::cout<<"[avg] started="<<avgScript<<std::endl;
        };
        int menuChoice=-1;
        auto holdWorld=[&](bool hold){if(hold==paused)return;paused=hold;if(paused){resumeScale=worldClock.scale();worldClock.setScale(0);}else worldClock.setScale(resumeScale>0?resumeScale:1);};
        // The title screen comes first when it is designed; otherwise the story starts at once.
        auto beginPlay=[&]{menuMode=0;avgHover=-1;if(menus.title.enabled){menuMode=1;avgHover=0;holdWorld(true);story.reset();std::cout<<"[menu] title"<<std::endl;}else startStory();};
        // Objects, player, camera, clock and a freshly loaded script as play began. Returning to the title does
        // this, so 开始游戏 there is a new game and not the rest of the last one.
        auto resetPlay=[&]{
            auto candidate=world.placements;candidate.restore(playStart.objects());auto previous=world.placements;world.placements=std::move(candidate);
            try{world.syncPlacements();}catch(...){world.placements=std::move(previous);world.syncPlacements();throw;}
            gameplayApi.showText({},{});runtimeWorld.clear();if(runtimeAudio)runtimeAudio->stopAllSpatial();
            characterPosition={gameplayScene.spawn.x,gameplayScene.floorY+.03f,gameplayScene.spawn.y};characterYaw=0;locomotionVelocity={};sinceGround=1;routeAt=0;
            if(character)character->reset(characterPosition,0);
#ifdef RME_HAS_PHYSICS
            if(physics)physics->position(UINT64_MAX,characterPosition);
#endif
            orbit.restore(playStartCamera);previousCamera=playStartCamera;syncPhysicsObjects();worldClock.adopt(playStartTime);if(paused)worldClock.setScale(0);
#ifdef RME_HAS_MONO
            gameScript.reset();if(!gameAssembly.empty())gameScript=std::make_unique<rme::script::MonoHost>(gameplayApi,gameAssembly);
#endif
            std::cout<<"[studio-play] reset objects="<<world.placements.objects().size()<<std::endl;
        };
        auto togglePlay=[&](const rme::gui::Action&action){
            if(playing){
                if(!editSnapshot)throw std::runtime_error("此游玩会话没有编辑快照，请使用 F12 退出");
                auto&snapshot=*editSnapshot;auto candidate=world.placements;candidate.restore(snapshot.objects,snapshot.selection);auto previous=world.placements;world.placements=std::move(candidate);
                try{world.syncPlacements();}catch(...){world.placements=std::move(previous);world.syncPlacements();throw;}
#ifdef RME_HAS_MONO
                gameScript.reset();
#endif
                gameplayApi.showText({},{});
                runtimeWorld.clear();if(runtimeAudio){runtimeAudio->stopAllSpatial();runtimeAudio->setPaused(false);}
#ifdef RME_HAS_PHYSICS
                physics.reset();physicsObjects.clear();
#endif
                std::cout<<"[studio-play] last position="<<characterPosition.x<<','<<characterPosition.y<<','<<characterPosition.z<<std::endl;
                playing=false;paused=false;locomotionVelocity={};characterPosition={gameplayScene.spawn.x,gameplayScene.floorY+.03f,gameplayScene.spawn.y};characterYaw=0;if(character)character->reset(characterPosition,0);
                worldClock.adopt(snapshot.worldTime);worldClock.setScale(snapshot.timeScale);orbit.restore(snapshot.camera);previousCamera=snapshot.camera;motionTime=snapshot.motionTime;motionPlaying=snapshot.motionPlaying;
#ifdef RME_HAS_MMD
                applyClip();if(mmdModel)mmdModel->seek(float(motionTime));
#endif
#ifdef RME_HAS_PARTICLES
                if(sparks){d->graphicsQueue().waitIdle();sparks->reset();}
#endif
                projectDirty=editWasDirty;editSnapshot.reset();preview->setGameplayControls(false);gui->playState(false);refreshEditor();
                story.reset();avgHover=-1;menuMode=0;
                std::cout<<"[studio-play] stopped restored_objects="<<world.placements.objects().size()<<std::endl;return;
            }
            if(networkOptions.enabled)throw std::runtime_error("请先退出联机会话，再开始本地游玩");
#ifndef RME_HAS_PHYSICS
            throw std::runtime_error("此构建没有启用 Bullet 物理");
#else
            configureGameplay(action);
            if(avgEnabled&&!avgScript.empty())rme::avg::Script::load(avgScript);
            auto snapshot=captureProject();rme::SceneDocument source;if(!rme::readSceneDocument(scene,source))throw std::runtime_error("无法读取游玩场景");
            rme::Vec3 feet{source.spawn.x,source.floorY+.03f,source.spawn.y};auto candidatePhysics=makePlayPhysics(source,feet);
#ifdef RME_HAS_MONO
            std::unique_ptr<rme::script::MonoHost> candidateScript;if(!gameAssembly.empty())candidateScript=std::make_unique<rme::script::MonoHost>(gameplayApi,gameAssembly);
#else
            if(!gameAssembly.empty())throw std::runtime_error("此构建没有启用 Mono 脚本");
#endif
            editWasDirty=projectDirty;editSnapshot=std::move(snapshot);physics=std::move(candidatePhysics);physicsObjects.clear();gameplayScene=std::move(source);characterPosition=feet;characterYaw=0;locomotionVelocity={};character->reset(feet,0);runtimeWorld.clear();
#ifdef RME_HAS_MONO
            gameScript=std::move(candidateScript);scriptEditor->show(false);
#endif
            if(runtimeAudio)runtimeAudio->stopAllSpatial();
            playing=true;paused=false;if(worldClock.scale()==0)worldClock.setScale(1);resumeScale=worldClock.scale();preview->setGameplayControls(true);gui->playState(true);syncPhysicsObjects();
            playStart=world.placements;playStartTime=worldClock.seconds();playStartCamera=orbit.state();beginPlay();
            std::cout<<"[studio-play] started objects="<<world.placements.objects().size()<<" position="<<characterPosition.x<<','<<characterPosition.y<<','<<characterPosition.z<<std::endl;
#endif
        };
        // A runtime started with --play tells its story at once.
        if(playing)try{beginPlay();}catch(const std::exception&e){std::cerr<<"[avg] "<<e.what()<<std::endl;if(runtimeMode)throw;}
        bool leaveRequested=false;
        double leaveStarted=0,guiNextStatus=0;
        // Presented frame rate over half-second samples, independent of world time and pausing.
        struct{std::chrono::steady_clock::time_point begin=std::chrono::steady_clock::now(),last=begin;unsigned frames=0;double worst=0,fps=0,ms=0,worstMs=0;}rate;
        auto startSession=[&](rme::net::Address address,bool hosting) {
            if(networkServer||(networkClient&&networkClient->connection()!=rme::net::Connection::Disconnected&&networkClient->connection()!=rme::net::Connection::Failed))
                throw std::runtime_error("请先断开现有会话");
            auto networkWorld=rme::net::loadWorld(networkScene.empty()?scene:networkScene);
            std::unique_ptr<rme::net::Server> server;
            auto endpoint=address;
            if(hosting) {
                auto config=clockOptions;config.start=worldClock.seconds();config.scale=worldClock.scale();
                server=std::make_unique<rme::net::Server>(address,networkWorld,rme::net::maxPlayers,config);
                endpoint.port=server->port();address.port=server->port();if(endpoint.host=="0.0.0.0")endpoint.host="127.0.0.1";
            }
            auto client=std::make_unique<rme::net::Client>(networkWorld.hash());client->connect(endpoint);
            if(!networkView)networkView=std::make_unique<rme::net::View>(*d,world.pipeline,world.white);
            networkClient=std::move(client);networkServer=std::move(server);
            networkOptions.enabled=true;networkOptions.host=hosting;networkOptions.address=address;
            networkState=rme::net::Connection::Connecting;networkPlayers.clear();leaveRequested=false;
            preview->setGameplayControls(true);
            std::cout<<"[gui-network] "<<(hosting?"host=":"join=")<<address.host<<':'<<address.port<<std::endl;
        };
        bool exitAfterCapture=false;std::chrono::steady_clock::time_point captureCloseDeadline;
        auto exitNow=[&](){
            if(frame==0&&(!capture.empty()||!maskCapture.empty())){
                RECT pending{};bool drawable=IsWindow(hwnd)&&GetClientRect(hwnd,&pending)&&pending.right>0&&pending.bottom>0&&!IsIconic(GetAncestor(hwnd,GA_ROOT));
                if(drawable){if(!exitAfterCapture)captureCloseDeadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);exitAfterCapture=true;quit=false;return false;}
                std::cout<<"[capture] canceled: window closed before a drawable frame"<<std::endl;capture.clear();maskCapture.clear();
            }
            return true;
        };
        while (!quit)
        {
            if(exitAfterCapture&&std::chrono::steady_clock::now()>captureCloseDeadline){std::cout<<"[capture] canceled: no drawable frame while closing"<<std::endl;capture.clear();maskCapture.clear();break;}
            MSG message;
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
            {
                if (message.message == WM_QUIT)
                    quit = true;
                if(menuMode&&playing&&message.hwnd==hwnd){
                    auto&buttons=(menuMode==1?menus.title:menus.pause).buttons;
                    auto hit=[&]{POINT p{GET_X_LPARAM(message.lParam),GET_Y_LPARAM(message.lParam)};for(size_t i=0;i<avgChoices.size();++i){auto&r=avgChoices[i];if(p.x>=r[0]&&p.x<r[2]&&p.y>=r[1]&&p.y<r[3])return int(i);}return -1;};
                    bool used=true;
                    if(message.message==WM_MOUSEMOVE){if(auto i=hit();i>=0)avgHover=i;used=false;}
                    else if(message.message==WM_LBUTTONDOWN){SetFocus(hwnd);if(auto i=hit();i>=0)menuChoice=i;}
                    else if(message.message==WM_KEYDOWN&&!(message.lParam&(1ll<<30))&&!buttons.empty()){
                        int n=int(buttons.size());
                        if(message.wParam==VK_UP||message.wParam=='W')avgHover=(std::max(avgHover,0)+n-1)%n;
                        else if(message.wParam==VK_DOWN||message.wParam=='S')avgHover=(avgHover+1)%n;
                        else if(message.wParam==VK_RETURN||message.wParam==VK_SPACE)menuChoice=std::max(avgHover,0);
                        else used=message.wParam!=VK_ESCAPE;
                    }
                    else used=message.message==WM_LBUTTONUP||message.message==WM_LBUTTONDBLCLK||message.message==WM_RBUTTONDOWN;
                    if(used)continue;
                }
                if(story&&!story->finished()&&playing&&message.hwnd==hwnd){
                    auto at=[&]{return POINT{GET_X_LPARAM(message.lParam),GET_Y_LPARAM(message.lParam)};};
                    auto hit=[&](POINT p){for(size_t i=0;i<avgChoices.size();++i){auto&r=avgChoices[i];if(p.x>=r[0]&&p.x<r[2]&&p.y>=r[1]&&p.y<r[3])return int(i);}return -1;};
                    bool used=true;
                    if(message.message==WM_MOUSEMOVE)avgHover=story->choosing()?hit(at()):-1,used=false;
                    else if(message.message==WM_LBUTTONDOWN){if(story->choosing()){if(auto i=hit(at());i>=0)story->choose(size_t(i));}else story->advance();SetFocus(hwnd);}
                    else if(message.message==WM_KEYDOWN&&!(message.lParam&(1ll<<30))&&(message.wParam==VK_SPACE||message.wParam==VK_RETURN)){if(story->choosing()){if(avgHover>=0)story->choose(size_t(avgHover));}else story->advance();}
                    else if(message.message==WM_KEYDOWN&&message.wParam>='1'&&message.wParam<='9'&&story->choosing())story->choose(size_t(message.wParam-'1'));
                    else used=message.message==WM_LBUTTONUP||message.message==WM_LBUTTONDBLCLK;
                    if(used){avgHover=story->choosing()?avgHover:-1;continue;}
                }
                if(gui->message(&message))continue;
#ifdef RME_HAS_MONO
                if (scriptEditor->message(&message))
                    continue;
#endif
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            if ((quit || !playing && GetForegroundWindow() == hwnd && (GetAsyncKeyState(VK_ESCAPE) & 0x8000))&&exitNow())
                break;
            if(auto code=exportJob.poll()){gui->exportBusy(false);auto log=exportJob.log();gui->feedback(log,*code!=0);std::cout<<"[studio-export] exit="<<*code<<'\n'<<log<<std::flush;}
            const double realDelta=monotonic.sample();
            float dt=float(realDelta);
            preview->updateKeys(dt);
            rme::InputState playKeys=preview->actions();
            if(playing&&!paused){pressClock+=realDelta;if(pressAt<pressTimes.size()&&pressClock>=pressTimes[pressAt].first){auto key=pressTimes[pressAt++].second;playKeys.set(key,true);playKeys.pressed[size_t(key)]=true;std::cout<<"[play-press] "<<pressAt<<std::endl;}}
            if(story&&!story->finished()){
                bool fast=playing&&preview->focused()&&(GetKeyState(VK_CONTROL)&0x8000);
                try{story->update(realDelta,fast);}catch(const std::exception&e){gui->feedback(e.what(),true);story.reset();}
                if(story){
                    for(auto&sound:story->takeSounds())try{rme::SpatialSound settings;settings.position=orbit.eye();audio().playSpatialFile(sound,settings);}catch(const std::exception&e){std::cerr<<"[avg] sound: "<<e.what()<<std::endl;}
                    for(auto&cue:story->takeMusic())try{
                        unsigned channel=cue.channel?rme::AudioSystem::MusicAmbient:rme::AudioSystem::MusicBgm;
                        if(cue.path.empty()){if(runtimeAudio)runtimeAudio->stopMusic(channel);std::cout<<"[avg] music channel="<<channel<<" stop"<<std::endl;}
                        else if(audio().playMusic(cue.path,float(cue.volume),true,.5f,channel))std::cout<<"[avg] music channel="<<channel<<" play="<<cue.path<<std::endl;
                    }catch(const std::exception&e){std::cerr<<"[avg] music: "<<e.what()<<std::endl;}
                    auto&history=story->history();
                    for(;storyLines<history.size();++storyLines)std::cout<<"[avg] line speaker="<<history[storyLines].first<<" text="<<history[storyLines].second<<std::endl;
                    if(story->finished()){std::cout<<"[avg] finished"<<std::endl;storyLines=0;}
                    if(story->choosing()!=storyChoosing){storyChoosing=story->choosing();if(storyChoosing)std::cout<<"[avg] choice options="<<story->view().choices.size()<<std::endl;else playEffect(projectAudio.menu,orbit.eye(),"menu");}
                }
            }
            if(playing&&menuChoice>=0&&menuMode){
                auto&screen=menuMode==1?menus.title:menus.pause;auto choice=size_t(menuChoice);menuChoice=-1;
                if(choice<screen.buttons.size())try{
                    auto action=screen.buttons[choice].action;std::cout<<"[menu] action="<<action<<std::endl;playEffect(projectAudio.menu,orbit.eye(),"menu");
                    if(action=="start"){menuMode=0;holdWorld(false);characterPosition={gameplayScene.spawn.x,gameplayScene.floorY+.03f,gameplayScene.spawn.y};characterYaw=0;if(character)character->reset(characterPosition,0);
#ifdef RME_HAS_PHYSICS
                        if(physics)physics->position(UINT64_MAX,characterPosition);
#endif
                        startStory();}
                    else if(action=="resume"){menuMode=0;holdWorld(false);}
                    else if(action=="continue"||action=="load"){if(!std::filesystem::exists(std::filesystem::u8path(quickSave)))throw std::runtime_error("还没有存档");restoreSession(rme::runtime::loadSession(quickSave));menuMode=0;holdWorld(false);}
                    else if(action=="save"){rme::runtime::saveSession(quickSave,sessionSnapshot());gui->feedback("进度已保存");}
                    else if(action=="title"){story.reset();menuMode=1;avgHover=0;holdWorld(true);resetPlay();}
                    else if(action=="quit"){if(runtimeMode){if(exitNow())break;}else{rme::gui::Action stop{rme::gui::ActionType::TogglePlay};togglePlay(stop);gui->feedback("已退出游玩");}}
                }catch(const std::exception&e){gui->feedback(e.what(),true);std::cerr<<"[menu] "<<e.what()<<std::endl;}
            }
            if(playing&&menus.pause.enabled&&menuMode!=1&&playKeys.wasPressed(rme::Key::Pause)){
                if(menuMode==2){menuMode=0;holdWorld(false);}else{menuMode=2;avgHover=0;holdWorld(true);}
                std::cout<<"[menu] pause="<<(menuMode==2)<<std::endl;
            }
            else if(playing&&menuMode==1){}
            else if(playing){auto&input=preview->actions();if(input.wasPressed(rme::Key::Pause)){paused=!paused;if(paused){resumeScale=worldClock.scale();worldClock.setScale(0);}else worldClock.setScale(resumeScale);SetWindowTextW(hwnd,runtimeMode?(paused?windowTitle+L" — 暂停":windowTitle).c_str():(paused?L"RME Play — Paused (Esc resume / F9 save / F10 load)":L"RME Play — Esc pause / F9 save / F10 load"));std::cout<<"[play] paused="<<paused<<std::endl;}try{if(input.wasPressed(rme::Key::SaveGame))rme::runtime::saveSession(quickSave,sessionSnapshot());if(input.wasPressed(rme::Key::LoadGame))restoreSession(rme::runtime::loadSession(quickSave));}catch(const std::exception&e){gui->feedback(e.what(),true);std::cerr<<"[play-save] "<<e.what()<<std::endl;}if(input.wasPressed(rme::Key::Quit)&&exitNow())break;}
            auto pendingActions=std::move(injectedActions);injectedActions.clear();
            for(auto&a:gui->takeActions())pendingActions.push_back(std::move(a));
            for(auto& action:pendingActions)try {
                guiNextStatus=0;
                using A=rme::gui::ActionType;
                if(action.type==A::ExportProject||action.type==A::CheckExportTarget){
                    if(exportJob.active())throw std::runtime_error("已有导出任务正在运行");
                    if(playing&&action.type==A::ExportProject)throw std::runtime_error("请先停止游玩，再导出编辑场景");
                    auto folder=std::filesystem::temp_directory_path()/(L"rme-studio-export-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64())+L"-"+std::to_wstring(++exportSerial));if(!std::filesystem::create_directories(folder))throw std::runtime_error("无法建立独立导出工作目录");
                    std::vector<std::wstring> arguments{L"--target="+std::filesystem::u8path(action.extra).wstring()};
                    if(action.type==A::CheckExportTarget)arguments.push_back(L"--check");
                    else {auto output=std::filesystem::u8path(action.text);if(output.empty())throw std::invalid_argument("请指定新导出目录");if(output.is_relative())output=std::filesystem::u8path(project().root())/output;auto snapshot=folder/L"game.rmeproj";rme::editor::saveProject(rme::editor::utf8(snapshot),captureProject());arguments.push_back(L"--project="+snapshot.wstring());arguments.push_back(L"--output="+std::filesystem::absolute(output).lexically_normal().wstring());arguments.push_back(L"--name="+std::filesystem::u8path(action.arguments.at(0)).wstring());arguments.push_back(L"--endpoint="+std::filesystem::u8path(action.arguments.at(1)).wstring());if(action.value!=0)arguments.push_back(L"--zip");}
                    exportJob.start(executableRoot/L"rme_export.exe",arguments,folder/L"export.log");gui->exportBusy(true);gui->feedback("正在导出；可继续编辑，导出使用点击时的场景快照。");std::cout<<"[studio-export] started target="<<action.extra<<std::endl;continue;
                }
                if(auto label=animeMode?animeEditLabel(action):nullptr){bool handled=false;recordEdit(label,0,false,[&]{handled=animeAction(action);});if(handled)continue;}
                else if(animeAction(action))continue;
                if(action.type==A::TogglePlay){togglePlay(action);gui->feedback(playing?"游玩中；F4 停止并恢复编辑":"已停止游玩并恢复编辑状态");continue;}
                if(action.type==A::ShowScriptEditor){
#ifdef RME_HAS_MONO
                    scriptEditor->show(true);gui->feedback("C# 脚本编辑器已打开");
#else
                    throw std::runtime_error("当前构建未启用 Mono 脚本编辑器");
#endif
                    continue;
                }
                if(action.type==A::MenuPreview){if(!action.text.empty())setMenus(action.text);menuPreview=int(action.value);avgHover=-1;continue;}
                if(action.type==A::SetBackground){
                    // value: 0 background, 1 floor, -1 both back to default; values = colour, text = image.
                    auto next=scenery;int target=int(action.value);auto&v=action.values;std::string label;
                    if(target<0){next={};label="恢复默认背景和地板";}
                    else if(target>1)throw std::invalid_argument("未知的背景目标");
                    else if(!v.empty()){
                        if(v.size()!=3)throw std::invalid_argument("颜色需要 R G B");std::array<float,3> c;
                        for(size_t k=0;k<3;++k){if(!std::isfinite(v[k])||v[k]<0||v[k]>1)throw std::invalid_argument("颜色须为 0–1");c[k]=float(v[k]);}
                        if(target==0){next.background=c;next.backgroundImage.clear();label="背景颜色";}else{next.floorColored=true;next.floorColor=c;next.floorImage.clear();label="地板颜色";}
                    } else {
                        if(action.text.empty())throw std::invalid_argument("需要颜色或图片");
                        auto file=rme::editor::utf8(std::filesystem::absolute(std::filesystem::u8path(action.text)).lexically_normal());
                        rme::editor::loadTexture(file); // a broken image leaves the scene as it was
                        if(target==0){next.backgroundImage=file;label="背景图片";}else{next.floorImage=file;label="地板图片";}
                    }
                    next.validate();
                    recordEdit(label,0,false,[&]{scenery=next;projectDirty=true;});auto failed=applyScenery();
                    auto&s=scenery;std::cout<<"[scenery] background="<<s.background[0]<<' '<<s.background[1]<<' '<<s.background[2]<<" image="<<(s.backgroundImage.empty()?"-":s.backgroundImage)
                        <<" floor="<<s.floorColored<<' '<<s.floorColor[0]<<' '<<s.floorColor[1]<<' '<<s.floorColor[2]<<" image="<<(s.floorImage.empty()?"-":s.floorImage)<<" floor_boxes="<<world.floorCount()<<std::endl;
                    if(!failed.empty())gui->feedback(failed,true);
                    else gui->feedback(target<0?"背景和地板已恢复默认":label+"已更改（随项目保存，游玩和导出的游戏也会用）");continue;}
                if(action.type==A::ConfigureMenu){recordEdit("菜单设计",0,false,[&]{setMenus(action.text);projectDirty=true;});gui->feedback("菜单设计已应用，可保存到项目");continue;}
                if(action.type==A::ConfigureAvg||action.type==A::NewAvgScript){
                    recordEdit("AVG 设置",0,action.type==A::NewAvgScript,[&]{
                        std::string file=action.text;
                        if(action.type==A::NewAvgScript){
                            auto folder=std::filesystem::u8path(project().root())/L"Scripts";std::filesystem::create_directories(folder);
                            auto path=folder/L"Story.rmeavg";for(int n=2;std::filesystem::exists(path);++n)path=folder/(L"Story"+std::to_wstring(n)+L".rmeavg");
                            if(!rme::writeTextAtomically(rme::editor::utf8(path),rme::avg::sampleScript()))throw std::runtime_error("无法写入示例剧本");
                            file=rme::editor::utf8(path);project().import(file);
                        }
                        if(!file.empty()){file=absoluteUtf8(file);rme::avg::Script::load(file);}
                        avgScript=file;avgEnabled=action.value!=0&&!file.empty();gui->avg(avgScript,avgEnabled);refreshEditor();projectDirty=true;
                    });
                    gui->feedback(avgEnabled?"AVG 剧本已启用，开始游玩时运行：":"AVG 剧本未启用");continue;
                }
                if(action.type==A::ConfigureGameplay){recordEdit(editLabel(action.type),0,false,[&]{configureGameplay(action);});gui->feedback("游玩人物："+rme::editor::utf8(std::filesystem::u8path(characterAsset).filename())+"（可保存到项目）");continue;}
                if(action.type==A::ApplyAudio){
                    auto&args=action.arguments;auto&v=action.values;if(args.size()!=5||v.size()!=4)throw std::invalid_argument("无效音乐与音效参数");
                    rme::editor::ProjectAudio next;std::string*paths[]={&next.bgm,&next.ambient,&next.jump,&next.footstep,&next.menu};
                    const char*names[]={"BGM","环境音","跳跃音效","脚步音效","菜单音效"};
                    for(size_t i=0;i<5;++i){
                        if(args[i].empty())continue;auto file=absoluteUtf8(args[i]);auto ext=lower(rme::editor::utf8(std::filesystem::u8path(file).extension()));
                        if(!std::filesystem::is_regular_file(std::filesystem::u8path(file)))throw std::invalid_argument(std::string(names[i])+"文件不存在："+args[i]);
                        if(ext!=".wav"&&ext!=".flac"&&ext!=".mp3")throw std::invalid_argument(std::string(names[i])+"须为 WAV / FLAC / MP3");
                        *paths[i]=file;
                    }
                    next.bgmVolume=float(v[0]);next.bgmLoop=v[1]!=0;next.ambientVolume=float(v[2]);next.effectsVolume=float(v[3]);next.validate();
                    recordEdit("音乐与音效",0,false,[&]{projectAudio=next;projectDirty=true;});gui->audio(projectAudio);
                    if(playing&&runtimeAudio){musicRunning=false;}   // restart the music with the new settings
                    std::cout<<"[audio-settings] bgm="<<projectAudio.bgm<<" ambient="<<projectAudio.ambient<<" jump="<<!projectAudio.jump.empty()<<" footstep="<<!projectAudio.footstep.empty()<<" menu="<<!projectAudio.menu.empty()<<std::endl;
                    gui->feedback("音乐与音效已应用：开始游玩时播放（可保存到项目）");continue;
                }
                if(action.type==A::PreviewMusic){
                    auto file=absoluteUtf8(action.text);unsigned channel=action.second!=0?rme::AudioSystem::MusicAmbient:rme::AudioSystem::MusicBgm;
                    if(!audio().playMusic(file,float(action.value),true,.3f,channel))throw std::runtime_error("无法播放："+action.text);
                    std::cout<<"[audio-preview] channel="<<channel<<" file="<<file<<std::endl;gui->feedback("试听中：点「停止试听」结束");continue;
                }
                if(action.type==A::StopPreview){if(runtimeAudio){runtimeAudio->stopMusic(rme::AudioSystem::MusicBgm);runtimeAudio->stopMusic(rme::AudioSystem::MusicAmbient);}std::cout<<"[audio-preview] stopped"<<std::endl;continue;}
                if(action.type==A::ApplyStack){
                    auto&v=action.values;if(v.size()!=6)throw std::invalid_argument("无效 2.5D 参数");
                    rme::stack::Options next;next.enabled=v[0]!=0;next.sideScroll=v[5]!=0;next.voxel=float(v[1]);next.maxSize=int(v[2]);next.shade=float(v[3]);next.pitchDegrees=float(v[4]);next.validate();
                    recordEdit("2.5D 设置",0,false,[&]{stackOptions=next;failedStacks.clear();projectDirty=true;});gui->stack(stackOptions);
                    std::cout<<"[stack] enabled="<<stackOptions.enabled<<" voxel="<<stackOptions.voxel<<" max="<<stackOptions.maxSize<<" shade="<<stackOptions.shade<<" pitch="<<stackOptions.pitchDegrees<<" side="<<stackOptions.sideScroll<<std::endl;
                    gui->feedback(!stackOptions.enabled?"2.5D 模式已关闭":stackOptions.sideScroll?"2.5D 横向卷轴已开启：侧视正交镜头，模型沿纵深切片；游玩时左右移动、空格跳跃（可保存到项目）":"2.5D 模式已开启：俯视正交镜头，模型按切片堆叠显示（可保存到项目）");continue;
                }
                if(action.type==A::ExportStack){
                    rme::ImportedModel merged;std::vector<rme::TxdTexture> images;size_t parts=0;
                    for(auto id:world.placements.selected()){
                        auto&o=world.placements.object(id);if(o.kind!="model")continue;auto data=world.dataFor(o);
                        auto prefix=std::to_string(parts++)+":";uint32_t base=uint32_t(merged.mesh.vertices.size()),first=uint32_t(merged.mesh.triangles.size()*3);
                        merged.mesh.vertices.insert(merged.mesh.vertices.end(),data.model.mesh.vertices.begin(),data.model.mesh.vertices.end());
                        for(auto t:data.model.mesh.triangles){t.a+=base;t.b+=base;t.c+=base;merged.mesh.triangles.push_back(t);}
                        auto surfaces=data.model.surfaces;if(surfaces.empty())surfaces.push_back({0,uint32_t(data.model.mesh.triangles.size()*3),""});
                        for(auto s:surfaces){s.firstIndex+=first;if(!s.texture.empty())s.texture=prefix+s.texture;merged.surfaces.push_back(s);}
                        for(auto image:data.images){image.name=prefix+image.name;images.push_back(std::move(image));}
                    }
                    if(!parts)throw std::invalid_argument("所选对象中没有静态模型");
                    auto slices=rme::stack::bake(merged,images,stackOptions);
                    int columns=std::min(slices.layers,std::max(1,16384/slices.width));
                    rme::stack::savePng(action.text,rme::stack::sheet(slices,stackOptions.shade,columns));
                    std::cout<<"[stack-export] file="<<action.text<<" parts="<<parts<<" layer="<<slices.width<<'x'<<slices.depth<<" layers="<<slices.layers<<" columns="<<columns<<" voxel="<<slices.voxel<<std::endl;
                    gui->feedback("切片图已导出："+action.text+"（每层 "+std::to_string(slices.width)+"×"+std::to_string(slices.depth)+"，共 "+std::to_string(slices.layers)+" 层，每行 "+std::to_string(columns)+" 层，底层在左上）");continue;
                }
                if(playing&&(action.type==A::MenuPreview))continue;
                if(playing&&action.type!=A::CloseEditor&&action.type!=A::TimeScale&&action.type!=A::ResetCamera&&action.type!=A::TogglePreview)throw std::runtime_error("请先停止游玩，再修改或保存项目");
                if(action.type==A::DragAsset){if(!playing)gui->hint(dragHint(action));continue;}
                if(action.type==A::Undo||action.type==A::Redo){stepHistory(action.type==A::Redo);continue;}
                if(projectAction(action))continue;
                bool handled=false;
                if(auto label=editLabel(action.type)){
                    // One slider drag is one step.
                    uint64_t merge=0;if(action.type==A::ApplySpectrum){auto now=worldClock.realSeconds();if(spectrumEdited<0||now-spectrumEdited>.8)spectrumGesture=++gesture;spectrumEdited=now;merge=spectrumGesture;}
                    recordEdit(label,merge,action.type==A::DeleteAsset,[&]{handled=editorAction(action);});
                }else handled=editorAction(action);
                if(handled) {using A=rme::gui::ActionType;if(action.type!=A::RefreshProject&&action.type!=A::SelectObjects&&action.type!=A::SelectRegion&&action.type!=A::SavePrefab)projectDirty=true;gui->feedback(editMessage.empty()?"编辑操作已完成":editMessage);editMessage.clear();continue;}
                if(action.type==A::TimeScale) {
                    if(gui->created()&&!networkOptions.enabled&&!playing)projectDirty=true;
                    if(networkServer)networkServer->setTimeScale(action.value);
                    else if(networkClient&&networkOptions.enabled)throw std::runtime_error("时间由服务器控制");
                    else worldClock.setScale(action.value);
                    std::cout<<"[gui-action] scale="<<action.value<<std::endl;
                }
                else if(action.type==A::StreamRange){projectDirty=true;world.setStreamRange(float(action.value),float(action.second));std::cout<<"[gui-action] range="<<action.value<<','<<action.second<<std::endl;}
                else if(action.type==A::ResetCamera){orbit.reset();std::cout<<"[gui-action] camera-reset"<<std::endl;}
                else if(action.type==A::TogglePreview){preview->toggle();std::cout<<"[gui-action] preview"<<std::endl;}
                else if(action.type==A::Join||action.type==A::Host)startSession(rme::net::parseAddress(action.text,action.type==A::Host),action.type==A::Host);
                else if(action.type==A::Leave){if(networkClient)networkClient->disconnect();leaveRequested=true;leaveStarted=worldClock.realSeconds();}
                gui->feedback("操作已提交");
            }catch(const std::exception&e){gui->feedback(e.what(),true);std::cerr<<"[gui-error] "<<e.what()<<std::endl;}
            if(quit&&exitNow())break;
            auto currentCamera=orbit.state();if(currentCamera.target.x!=previousCamera.target.x||currentCamera.target.y!=previousCamera.target.y||currentCamera.target.z!=previousCamera.target.z||currentCamera.yaw!=previousCamera.yaw||currentCamera.pitch!=previousCamera.pitch||currentCamera.distance!=previousCamera.distance||currentCamera.fov!=previousCamera.fov){if(gui->created()&&!networkOptions.enabled&&!playing)projectDirty=true;previousCamera=currentCamera;}
            gui->projectInformation(activeProjectFile,projectDirty);
            gui->history(history.undo()?history.undo()->label:"",history.redo()?history.redo()->label:"",history.serial());
            preview->editorTools(gui->created()&&!networkOptions.enabled&&!playing,placeMode);
            for(auto&event:preview->takeSelections())try {
                RECT view{};GetClientRect(hwnd,&view);auto eye=orbit.eye();auto state=orbit.state();auto camera=viewCamera(float(std::max(1L,view.right))/std::max(1L,view.bottom));
                auto rect=event.rect;
                if(event.kind==rme::preview::SelectionEvent::Kind::Press){++gesture;auto ray=rme::editor::viewRay(camera,rect[0],rect[1]);auto id=world.placements.pick(ray);float t=0;bool selected=id&&std::find(world.placements.selected().begin(),world.placements.selected().end(),*id)!=world.placements.selected().end();bool drag=id&&!event.additive&&(selected||!placeMode)&&rme::rayVsGround(ray,placementPlane,t);if(drag&&!selected)world.placements.select(std::span(&*id,1));preview->objectDrag(drag);if(drag)dragOffset=world.placements.pivot()-(ray.origin+ray.dir*t);continue;}
                if(event.kind==rme::preview::SelectionEvent::Kind::Rectangle)world.placements.selectRect(camera,{rect[0],rect[1],rect[2],rect[3]},event.additive);
                else {auto ray=rme::editor::viewRay(camera,rect[2],rect[3]);if(event.kind==rme::preview::SelectionEvent::Kind::Point){auto id=world.placements.pick(ray);if(id)world.placements.select(std::span(&*id,1),event.additive);else{if(!event.additive)world.placements.select({});
                        // The playable character is configuration rather than a placed object; clicking it picks its asset.
                        rme::AABB body{characterPosition-rme::Vec3{.5f,0,.5f},characterPosition+rme::Vec3{.5f,2.f,.5f}};float hit=0;if(character&&rme::rayVsAABB(ray,body,hit)){refreshEditor();gui->pickAsset(characterAsset);gui->feedback("已选游玩角色素材；在资产栏选其他模型后点「设为人物」即可替换");}}}
                    else recordEdit("移动",gesture,false,[&]{float t=0;if(!rme::rayVsGround(ray,placementPlane,t))throw std::runtime_error("未命中摆放平面，请把视角朝向地面");auto old=world.placements;try{world.placements.placeSelection(ray.origin+ray.dir*t+(event.kind==rme::preview::SelectionEvent::Kind::Drag?dragOffset:rme::Vec3{}),placementSnap);world.syncPlacements();syncDynamicPlacement();}catch(...){world.placements=std::move(old);world.syncPlacements();syncDynamicPlacement();throw;}projectDirty=true;auto p=world.placements.pivot();std::cout<<"[editor-placement] click="<<p.x<<','<<p.y<<','<<p.z<<std::endl;});}
                if(event.kind!=rme::preview::SelectionEvent::Kind::Drag&&!world.placements.selected().empty()){auto&picked=world.placements.selected();gui->feedback(picked.size()==1?"已选中："+world.placements.object(picked[0]).name+"（可拖动，Del 删除，Ctrl+Z 撤销）":"已选中 "+std::to_string(picked.size())+" 个对象");}
                refreshEditor();std::cout<<"[editor-selection] mouse selected="<<world.placements.selected().size()<<std::endl;
            }catch(const std::exception&e){gui->feedback(e.what(),true);std::cerr<<"[gui-error] "<<e.what()<<std::endl;}
            if(gui->created()&&placementRevision!=world.placements.revision())refreshEditor();
            world.selectionOutline();
            if (networkClient)
            {
                rme::net::MoveInput movement;
                if (networkScripted) movement = scriptedInput;
                else if (preview->focused())
                {
                    const auto& actions=preview->actions();
                    float x=actions.axis(rme::Key::StrafeLeft,rme::Key::StrafeRight);
                    float z=actions.axis(rme::Key::Back,rme::Key::Forward);
                    auto forward = rme::Vec3{-std::sin(orbit.yaw()), 0, -std::cos(orbit.yaw())}; // from the yaw: defined even looking straight down
                    auto right = rme::cross(forward, {0,1,0});
                    auto direction = forward*z + right*x;
                    float scale = std::max(1.f, rme::length(direction));
                    movement = {direction.x/scale, direction.z/scale, actions.active(rme::Key::Sprint)};
                }
                if (networkServer) networkServer->update(realDelta);
                networkClient->update(realDelta, movement);
                networkPlayers = networkClient->players();
                if (networkState != networkClient->connection())
                {
                    networkState = networkClient->connection();
                    if(networkState==rme::net::Connection::Failed&&gui->created())gui->feedback("连接失败，原因码 "+std::to_string(networkClient->disconnectReason()),true);
                    if(networkState==rme::net::Connection::Connected)worldClock.adopt(networkClient->worldSeconds());
                    std::cout << "[net] state=" << rme::net::connectionName(networkState)
                              << " id=" << networkClient->id() << " reason=" << networkClient->disconnectReason() << std::endl;
                }
                if (networkState == rme::net::Connection::Failed && !gui->created())
                    throw std::runtime_error("network connection failed, reason=" + std::to_string(networkClient->disconnectReason()));
                for (const auto& actor : networkPlayers)
                    if (actor.id == networkClient->id() && !networkFreeCamera) orbit.follow(actor.position + rme::Vec3{0,1,0});
                networkReport += dt;
                if (networkOptions.report && networkReport >= 1)
                {
                    networkReport = 0;
                    std::cout << "[net] players=" << networkPlayers.size() << " id=" << networkClient->id()
                              << " tick=" << networkClient->serverTick() << std::endl;
                }
            }
            if(leaveRequested && (!networkClient || networkClient->connection()==rme::net::Connection::Disconnected
                || networkClient->connection()==rme::net::Connection::Failed || worldClock.realSeconds()-leaveStarted>1)) {
                if(networkServer)worldClock.setScale(networkServer->timeScale());
                else if(networkClient && networkClient->clockStatus().initialized)worldClock.setScale(networkClient->clockStatus().scale);
                networkClient.reset();networkServer.reset();networkView.reset();networkPlayers.clear();
                networkOptions.enabled=false;networkOptions.host=false;leaveRequested=false;preview->setGameplayControls(false);
                gui->feedback("已断开会话");std::cout<<"[gui-network] left"<<std::endl;
            }
            if(runtimeAudio){auto state=orbit.state();runtimeAudio->setListener({orbit.eye(),state.target-orbit.eye()});{bool hold=playing&&worldClock.scale()==0&&menuMode==0;/* title / Esc menus hold the world, not the music */if(hold!=runtimeAudio->paused()){runtimeAudio->setPaused(hold);std::cout<<"[audio] paused="<<hold<<std::endl;}}runtimeAudio->collectVoices();if(!audioDevice){std::vector<float> scratch(size_t(std::clamp(realDelta,0.,.1)*48000)*2);if(!scratch.empty())runtimeAudio->render(scratch.data(),uint32_t(scratch.size()/2));}}
            if(networkClient && networkClient->connection()==rme::net::Connection::Connected)
                worldFrame=worldClock.follow(realDelta,networkClient->worldSeconds());
            else worldFrame=worldClock.advance(realDelta,limit?std::optional<double>(1./60):std::nullopt);
            animeTick();
            world.update(orbit.state().target,worldFrame,networkClient?networkClient->clockStatus().rtt*.5:0);
            syncPhysicsObjects();
            // A press lasts one rendered frame, and above 60 FPS most frames run no fixed step: keep it for
            // the next step, or until landing when it came slightly early. A key that worked a menu or
            // story must be let go before it jumps.
            if(!playing||paused||menuMode||(story&&!story->finished())){jumpBlocked=true;jumpWanted=0;}
            else if(!playKeys.wasPressed(rme::Key::Interact)&&!playKeys.active(rme::Key::Interact))jumpBlocked=false;
            if(!jumpBlocked&&playKeys.wasPressed(rme::Key::Interact))jumpWanted=.15f;
            gameplayApi.input=playKeys;
            std::vector<rme::runtime::ObjectState> runtimeObjects;
            for(auto&o:world.placements.objects())runtimeObjects.push_back({o.id,o.placement.position,o.placement.yaw});
            runtimeWorld.synchronize(runtimeObjects);
            for(unsigned tick=0;tick<worldFrame.steps;++tick)
            {
                runtimeWorld.fixedUpdate(1.f/rme::time::frequency);
                bool routeJump=false;rme::Vec3 routeStep{};
                if(!route.empty()&&playing){
                    if(routeAt<route.size()){auto&p=route[routeAt];rme::Vec3 to{p.x-characterPosition.x,0,p.z-characterPosition.z};float left=rme::length(to);if(left<.2f){routeJump=p.jump;++routeAt;std::cout<<"[play-path] reached="<<routeAt<<'/'<<route.size()<<" position="<<characterPosition.x<<','<<characterPosition.y<<','<<characterPosition.z<<std::endl;}else routeStep=to*(1/left);}
                    else {routeRest+=1./rme::time::frequency;if(routeRest>=2){routeRest=0;routeJump=true;}}
                    gameplayApi.input.set(rme::Key::Interact,routeJump);
                }
#ifdef RME_HAS_MONO
                if(gameScript)try{gameScript->update(float(worldFrame.world),1.f/rme::time::frequency);auto log=gameScript->takeLog();if(!log.empty())std::cout<<"[game-script] "<<log<<std::flush;}catch(const std::exception&e){gui->feedback(e.what(),true);std::cerr<<"[game-script] disabled: "<<e.what()<<std::endl;gameScript.reset();gameplayApi.showText({},{});}
#endif
                float characterStep=1.f/rme::time::frequency,actualSpeed=0;
#ifdef RME_HAS_PHYSICS
                if(physics){auto&input=playKeys;auto forward=rme::Vec3{-std::sin(orbit.yaw()),0,-std::cos(orbit.yaw())};auto right=rme::cross(forward,{0,1,0});auto direction=playScripted?rme::Vec3{playX,0,playZ}:forward*input.axis(rme::Key::Back,rme::Key::Forward)+right*input.axis(rme::Key::StrafeLeft,rme::Key::StrafeRight);
                    // 2.5D side-scrolling: only left / right along the screen, on the lane where play started.
                    bool lane=stackOptions.enabled&&stackOptions.sideScroll;if(lane){direction=right*(playScripted?playX:input.axis(rme::Key::StrafeLeft,rme::Key::StrafeRight));if(!sideLane)sideLane=physics->position(UINT64_MAX).z;}if(!route.empty())direction=routeStep;if(story&&!story->finished())direction={};float magnitude=rme::length(direction);if(magnitude>1)direction=direction*(1/magnitude);float speed=input.active(rme::Key::Sprint)||!route.empty()?5.f:2.f;auto before=physics->position(UINT64_MAX);physics->moveCharacter(UINT64_MAX,direction*(speed*characterStep));playClock+=characterStep;bool scriptedJump=playJumpAt>=0&&!scriptedJumped&&playClock>=playJumpAt;if(scriptedJump)scriptedJumped=true;
                    bool ground=physics->grounded(UINT64_MAX);sinceGround=ground?0:sinceGround+characterStep;
                    // Up to a tenth of a second after running off an edge still counts as the ground.
                    if((jumpWanted>0||scriptedJump||routeJump)&&(ground||sinceGround<=.1f)){playEffect(projectAudio.jump,physics->position(UINT64_MAX),"jump");physics->jump(UINT64_MAX,4.5f,true);jumpWanted=0;sinceGround=1;}jumpWanted-=characterStep;physics->step(characterStep);characterPosition=physics->position(UINT64_MAX);if(lane&&sideLane&&std::abs(characterPosition.z-*sideLane)>1e-4f){characterPosition.z=*sideLane;physics->position(UINT64_MAX,characterPosition);}auto delta=characterPosition-before;delta.y=0;auto measured=delta*(1/characterStep);locomotionVelocity=locomotionVelocity+(measured-locomotionVelocity)*(1-std::exp(-12.f*characterStep));actualSpeed=rme::length(locomotionVelocity);
                    // One footstep per stride while walking on the ground (shorter strides when running).
                    if(physics->grounded(UINT64_MAX)&&actualSpeed>.4f){stepTravel+=rme::length(delta);float stride=actualSpeed>3.f?.9f:.6f;if(stepTravel>=stride){stepTravel=0;playEffect(projectAudio.footstep,characterPosition,"footstep");}}else if(actualSpeed<=.4f)stepTravel=0;if(actualSpeed>.08f)characterYaw=std::atan2(locomotionVelocity.x,locomotionVelocity.z);orbit.follow(characterPosition+rme::Vec3{0,.9f,0});}
#endif
                if(character)character->update(characterPosition,characterYaw,actualSpeed,characterStep);
#ifdef RME_HAS_MONO
                scriptEditor->update(1.f/rme::time::frequency);
                if(scriptPlugin)scriptPlugin->update(1.f/rme::time::frequency);
#endif
#ifdef RME_HAS_MMD
                if(controllerModel)controllerModel->advance(1.f/rme::time::frequency,false);
                if(mmdModel && !motionPlaying)mmdModel->advance(0,false,true);
                if(mmdModel && motionPlaying){
                    float step=1.f/rme::time::frequency;motionTime+=step;
                    if(!motionClip.keys.empty()) {
                        motionTime=std::fmod(motionTime,motionClip.duration);applyClip();mmdModel->seek(float(motionTime));
                    } else {mmdModel->advance(step);motionTime=mmdModel->time();}
                }
#endif
#ifdef RME_HAS_LIVE2D
                if(liveModel)liveModel->update(1.f/rme::time::frequency);
#endif
            }
#ifdef RME_HAS_MONO
            if(!worldFrame.steps)scriptEditor->update(0);
            if(scriptPlugin)scriptPlugin->poll();
#endif
            if(gui->created()&&worldFrame.real>=guiNextStatus) {
                guiNextStatus=worldFrame.real+.1;
            rme::gui::Status panel;
            panel.backend=backend==Backend::Vulkan?"Vulkan":"D3D12";panel.device=d->name();
            {auto now=std::chrono::steady_clock::now();double elapsed=std::chrono::duration<double>(now-rate.begin).count();if(elapsed>=.5){rate.fps=rate.frames/elapsed;rate.ms=rate.frames?elapsed*1000/rate.frames:0;rate.worstMs=rate.worst;rate.frames=0;rate.worst=0;rate.begin=now;}}
            panel.fps=rate.fps;panel.frameMs=rate.ms;panel.worstMs=rate.worstMs;
            panel.real=worldFrame.real;panel.world=worldFrame.world;panel.tick=worldFrame.tick;panel.dropped=worldClock.dropped();
            panel.scale=networkServer?networkServer->timeScale():(networkClient?networkClient->clockStatus().scale:worldClock.scale());
            panel.clockEditable=!networkOptions.enabled||bool(networkServer);
            auto streaming=world.streamState();auto config=world.streamConfig();
            panel.streaming=config.enabled;panel.loadRadius=config.loadRadius;panel.unloadRadius=config.unloadRadius;
            panel.resident=streaming.resident;panel.queued=streaming.queued;panel.loading=streaming.loading;panel.ready=streaming.ready;panel.failed=streaming.failed;
            panel.residentBytes=streaming.residentBytes;panel.budgetBytes=config.gpuBudget;
            panel.network=networkServer?"本机房间 / ":networkClient?"客户端 / ":"离线";
            if(networkClient)panel.network+=rme::net::connectionName(networkClient->connection());
            panel.address=networkOptions.address.host+":"+std::to_string(networkServer?networkServer->port():networkOptions.address.port);
            panel.players=unsigned(networkPlayers.size());panel.localId=networkClient?networkClient->id():0;
            panel.rtt=networkClient?networkClient->clockStatus().rtt:0;
            panel.canStart=!networkServer&&(!networkClient||networkClient->connection()==rme::net::Connection::Disconnected||networkClient->connection()==rme::net::Connection::Failed);
            panel.canLeave=bool(networkServer)||(networkClient&&networkClient->connection()!=rme::net::Connection::Disconnected);
            panel.motionTime=motionTime;panel.motionDuration=motionClip.duration;panel.motionPlaying=motionPlaying;
            panel.model=editorModelName;panel.pluginState=pluginState;
#ifdef RME_HAS_MONO
            if(scriptPlugin)panel.pluginState+= " / "+scriptPlugin->status()+"\n"+scriptPlugin->diagnostics();
#endif
#ifdef RME_HAS_PARTICLES
            panel.particles=bool(sparks);panel.particleTicks=sparks?sparks->ticks():0;
#endif
            gui->update(panel);
            }
            RECT area;
            GetClientRect(hwnd, &area);
            uint32_t w = area.right, h = area.bottom;
            if (!w || !h)
            {
                Sleep(10);
                continue;
            }
            const uint32_t windowW = w, windowH = h;
            if (w != swapWidth || h != swapHeight)
            {
                d->resize(w, h);
                swapWidth = w;
                swapHeight = h;
            }
            if(animeExport.active&&!animeExport.cpu2d&&timeline.exportWidth>0){w=uint32_t(timeline.exportWidth);h=uint32_t(timeline.exportHeight);}
            if (w != width || h != height)
                targets(w, h);
            // Project music starts with Play (also in exported games) and stops with it.
            if(playing!=musicRunning){
                musicRunning=playing;
                if(playing){
                    if(!projectAudio.bgm.empty()&&audio().playMusic(projectAudio.bgm,projectAudio.bgmVolume,projectAudio.bgmLoop,.5f,rme::AudioSystem::MusicBgm))std::cout<<"[bgm] play="<<projectAudio.bgm<<std::endl;
                    if(!projectAudio.ambient.empty()&&audio().playMusic(projectAudio.ambient,projectAudio.ambientVolume,true,1.f,rme::AudioSystem::MusicAmbient))std::cout<<"[ambient] play="<<projectAudio.ambient<<std::endl;
                }else if(runtimeAudio&&(runtimeAudio->musicPlaying()||runtimeAudio->musicPlaying(rme::AudioSystem::MusicAmbient))){
                    runtimeAudio->stopMusic(rme::AudioSystem::MusicBgm);runtimeAudio->stopMusic(rme::AudioSystem::MusicAmbient);std::cout<<"[bgm] stop"<<std::endl;
                }
            }
            orbit.lockPitch(stackOptions.enabled?stackOptions.pitchDegrees*3.14159265f/180:-1.f);
            orbit.lockYaw(stackOptions.enabled&&stackOptions.sideScroll,0);   // side view: looking along -z, +x to the right
            if(!playing||!(stackOptions.enabled&&stackOptions.sideScroll))sideLane.reset();
            if(!playing){playClock=0;scriptedJumped=false;}
            world.hideModels=stackOptions.enabled;
            world.showLightMarkers=!playing&&!runtimeMode;
            if(stackOptions.enabled){
                if(!stacks)stacks=std::make_unique<rme::stack::Renderer>(*d,runtimeShaderDirectory);
                std::set<std::string> used;
                for(auto&o:world.placements.objects()){
                    if(o.kind!="model")continue;auto key=world.stackKey(o,stackOptions);used.insert(key);
                    if(stacks->has(key)||failedStacks.contains(key))continue;
                    try{auto started=std::chrono::steady_clock::now();auto data=world.dataFor(o,false);auto slices=rme::stack::bake(data.model,data.images,stackOptions);stacks->upload(key,slices);
                        std::cout<<"[stack] baked="<<o.name<<" size="<<slices.width<<'x'<<slices.depth<<" layers="<<slices.layers<<" voxel="<<slices.voxel<<" surface="<<slices.surface<<" filled="<<slices.filled
                                 <<" ms="<<std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-started).count()<<std::endl;}
                    catch(const std::exception&e){failedStacks.insert(key);gui->feedback(std::string("2.5D 切片失败：")+o.name+"："+e.what(),true);}
                }
                stacks->retain(used);
            }else if(stacks&&stacks->count())stacks->retain({});
            auto eye=orbit.eye();const auto& view=orbit.state();
            auto camera=viewCamera(float(w)/h);
            float vp[16];
            camera.viewProj(vp);
            auto f = d->beginFrame();
            if (!f)
            {
                d->resize(windowW, windowH);
                continue;
            }
            auto &c = *f.commands;
            if(mediumState.enabled&&!std::any_of(world.placements.objects().begin(),world.placements.objects().end(),[&](auto&o){return o.id==mediumState.target;})){mediumState.enabled=false;gui->medium(mediumState);gui->feedback("介质目标已被替换，已恢复普通渲染。");projectDirty=true;}
            world.volumeTarget=mediumState.enabled?mediumState.target:0;
            if(mediumState.enabled){auto&o=world.placements.object(mediumState.target);bool changed=volumeTarget!=o.id;
              if(!volumeRenderer)volumeRenderer=std::make_unique<rme::rs::Volume>(*d,runtimeShaderDirectory);
              std::span<const rme::Vertex> vertices;
#ifdef RME_HAS_MMD
              if(o.kind=="mmd"&&mmdModel){vertices=mmdModel->vertices();if(changed){volumeRenderer->mesh(vertices,mmdModel->indices());}}
              else
#endif
              {if(changed||volumeRevision!=world.placements.revision()){auto data=world.dataFor(o);volumeVertices=std::move(data.model.mesh.vertices);std::vector<uint32_t> indices;for(auto&t:data.model.mesh.triangles){indices.push_back(t.a);indices.push_back(t.b);indices.push_back(t.c);}if(changed||indices!=volumeIndices){volumeIndices=std::move(indices);volumeRenderer->mesh(volumeVertices,volumeIndices);}}vertices=volumeVertices;}
              volumeTarget=o.id;volumeRevision=world.placements.revision();volumeRenderer->prepare(c,mediumState,world.lights,vp,eye,vertices);
              if(frame%60==0){auto&cloud=volumeRenderer->cloud();std::cout<<"[DPFMS] samples="<<cloud.samples.size()<<" strain="<<cloud.strain<<" curvature="<<cloud.curvature<<" area="<<cloud.areaRatio<<std::endl;}
            }
#ifdef RME_HAS_MMD
            if(mmdRenderer){mmdRenderer->setLighting(world.lights);mmdRenderer->setSunShadow(world.sunTexture,world.sunBuffer);}
#endif
            world.prepare(c);
            if(stackOptions.enabled&&stacks)stacks->prepare(c);
            if(character)character->prepare(c,world.lights,world.sunTexture,world.sunBuffer);
            for(auto&a:actors)if(a.skin)a.skin->prepare(c,world.lights,world.sunTexture,world.sunBuffer);
            if (networkView) networkView->prepare(c, networkPlayers, networkClient->id());

#ifdef RME_HAS_MMD
            if (mmdRenderer)
            {
                mmdRenderer->prepare(c);
            }
#endif
#ifdef RME_HAS_PARTICLES
            if (sparks)
            {
#ifdef RME_HAS_MMD
                if (mmdModel)
                    sparks->updateCollisionMesh(mmdModel->vertices());
#endif
                sparks->prepare(c, float(worldFrame.simulationDelta));
            }
#endif
#ifdef RME_HAS_LIVE2D
            if (liveRenderer)
            {
                liveRenderer->prepare(c);
            }
#endif
            rme::FrameGraph graph;
            auto sceneColor = graph.importTexture("HDR", hdr), z = graph.importTexture("depth", depth),
                 output = graph.importTexture("LDR", ldr), swap = graph.importTexture("swapchain", f.color);
            auto shadow=graph.importTexture("directional shadow map",world.sunTexture);
            graph.addPass("directional sun shadow",{rme::FrameGraph::write(shadow,ResourceState::DepthWrite)},[&](CommandList&){Rendering r;r.depth=world.sunTexture;c.beginRendering(r);world.renderSun(c);if(world.sunEnabled&&character)character->drawShadow(c,world.sun.matrix);
                if(world.sunEnabled)for(auto&a:actors)if(a.skin)a.skin->drawShadow(c,world.sun.matrix);
#ifdef RME_HAS_MMD
                if(world.sunEnabled&&mmdRenderer)mmdRenderer->drawShadow(c,world.sun.matrix);
#endif
                c.endRendering();});
            std::vector<rme::FrameGraph::Use> sceneUses{rme::FrameGraph::write(sceneColor),rme::FrameGraph::write(z,ResourceState::DepthWrite)};
            sceneUses.push_back(rme::FrameGraph::read(shadow,ResourceState::DepthRead));
            if(world.gpuDriven){auto args=world.cull(graph,vp,float(h)/(2*std::tan(view.fov*.5f)));if(args!=UINT32_MAX)sceneUses.push_back(rme::FrameGraph::readBuffer(args,BufferState::Indirect));}
            graph.addPass("scene",sceneUses,
                          [&](CommandList &) {
                              Rendering r;
                              // The picked colour is what shows after tone mapping: undo the tone map
                              // (c / (1 + c), gamma 2.2) for the HDR clear value; the default keeps its exact value.
                              std::array<float,3> clear{.23f,.38f,.64f};
                              if(scenery.background!=rme::editor::defaultBackground)for(size_t k=0;k<3;++k){float x=std::min(std::pow(std::clamp(scenery.background[k],0.f,1.f),2.2f),.985f);clear[k]=x/(1-x);}
                              r.colors = {{hdr, {clear[0], clear[1], clear[2], 1}}};
                              r.depth = depth;
                              c.beginRendering(r);
                              if(backdrop){ // background image fills the view, cropped to keep its shape
                                  float aspect=float(w)/float(std::max(h,1u));std::array<float,4> scale{1,1,0,0};
                                  if(aspect>backdropAspect)scale[1]=backdropAspect/aspect;else scale[0]=aspect/backdropAspect;
                                  c.setPipeline(backdropPipeline);c.setBindings(backdropGroup);c.setConstants(bytes(scale));c.draw(3);}
                              world.render(c, vp, eye);
                              if(stackOptions.enabled&&stacks)for(auto&o:world.placements.objects())if(o.kind=="model"&&o.id!=world.volumeTarget)
                                  stacks->draw(c,vp,world.stackKey(o,stackOptions),o.placement.position,o.placement.yaw,o.placement.scale,stackOptions.shade);
                              if(character)character->draw(c,vp,eye,float(h)/(2*std::tan(view.fov*.5f)));
                              for(auto&a:actors)if(a.skin)a.skin->draw(c,vp,eye,float(h)/(2*std::tan(view.fov*.5f)));
                              if (networkView) networkView->draw(c, vp, eye);
                              c.endRendering();
                          });
            auto full = [&](Texture target, Pipeline pipeline, BindingGroup group) {
                Rendering r;
                r.colors = {{target}};
                c.beginRendering(r);
                c.setPipeline(pipeline);
                c.setBindings(group);
                c.draw(3);
                c.endRendering();
            };
#ifdef RME_HAS_MMD
            if(mmdRenderer&&!(mediumState.enabled&&mediumState.target==mmdObjectId))mmdRenderer->addPasses(graph,sceneColor,hdr,z,depth,vp,eye,false,true,shadow);
#endif
            if(character)character->addPasses(graph,sceneColor,hdr,z,depth,vp,eye,shadow);
            if(animeMode){animeLook.line[1]=std::max(.5f,orbit.state().distance);scenePost->look(animeLook);
                scenePost->layer(animeExport.active&&!animeExport.cpu2d&&timeline.exportLayers?animeExport.layer:0);}
            // RollingAnime 3D + 2D: the exposed cel drawings over the 3D picture (not in the colour /
            // line layer passes of a layer export). 赛璐璐吃撮影 lays them into the scene colour here,
            // before the 撮影 pass; otherwise they go on the finished frame further down.
            bool celsOver3dNow=animeMode&&!timeline.mode2d&&timeline.celsOver3d&&!playing&&w&&h&&!(animeExport.active&&timeline.exportLayers&&animeExport.layer>0)&&hasCels();
            auto updateCelOverlay=[&](bool hdrSpace){
                auto cam=rme::anime::camera2d(timeline,animeFrame);
                std::string key=std::to_string(w)+'x'+std::to_string(h)+'/'+std::to_string(cels.revision())+'/'+(hdrSpace?"hdr/":"ldr/")+std::to_string(cam.x)+','+std::to_string(cam.y)+','+std::to_string(cam.zoom)+','+std::to_string(cam.rotation);
                for(auto&t:timeline.tracks)if(rme::anime::isCel(t.target)&&!t.hidden)key+='/'+t.target+'='+std::to_string(rme::anime::exposedDrawing(timeline,rme::anime::celLayer(t.target),animeFrame))+'*'+std::to_string(t.opacity)+rme::anime::blendName(t.blend);
                for(auto&t:timeline.tracks)if(rme::anime::isPegbar(t.target)&&!t.hidden){auto p=rme::anime::pegbar(timeline,rme::anime::pegbarLayer(t.target),animeFrame);key+='/'+t.target+'='+std::to_string(p.x)+','+std::to_string(p.y)+','+std::to_string(p.zoom)+','+std::to_string(p.rotation);}
                if(key==celOverlayKey)return;
                auto image=rme::anime::compose(timeline,animeFrame,cels.lookup(),int(w),int(h),{0,0,0,0});
                auto texture=d->createTexture({w,h,1,1,Format::RGBA8,TextureUsage::Sampled,"cel layer over 3D"},std::as_bytes(std::span(image.rgba)));
                if(celOverlayGroup)d->destroy(celOverlayGroup);if(celDepthGroup){d->destroy(celDepthGroup);celDepthGroup={};}if(celOverlay)d->destroy(celOverlay);
                celOverlay=texture;Binding binding{0,celOverlay};
                celOverlayGroup=d->createBindings(hdrSpace?celHdrPipeline:avgPipeline,std::span(&binding,1));celOverlayKey=key;
                if(hdrSpace)celDepthGroup=d->createBindings(celDepthPipeline,std::span(&binding,1));
            };
            if(celsOver3dNow&&timeline.celsInPhoto){
                updateCelOverlay(true);
                graph.addPass("cels into 撮影",{rme::FrameGraph::write(sceneColor)},[&](CommandList&){c.transition(celOverlay,ResourceState::ShaderRead);Rendering r;r.colors={{hdr,{0,0,0,1},false}};c.beginRendering(r);c.setPipeline(celHdrPipeline);c.setBindings(celOverlayGroup);c.draw(3);c.endRendering();});
                // and the opaque paint takes over the depth, so the 3D it hides is gone from the
                // picture; the painting's own coverage then keeps the AO and the ink lines off it,
                // rim included. Half-transparent paint leaves the depth alone and keeps its lines.
                graph.addPass("cels occlude 3D",{rme::FrameGraph::write(z,ResourceState::DepthWrite)},[&](CommandList&){Rendering r;r.depth=depth;r.clearDepthEnabled=false;c.beginRendering(r);c.setPipeline(celDepthPipeline);c.setBindings(celDepthGroup);c.draw(3);c.endRendering();});
            }
            scenePost->cels(celsOver3dNow&&timeline.celsInPhoto?celOverlay:rme::rhi::Texture{});
            auto toneSource=aoEnabled?scenePost->addAo(graph,sceneColor,z,camera):sceneColor;
#ifdef RME_HAS_PARTICLES
            if(sparks)sparks->addPasses(graph,toneSource,aoEnabled?scenePost->output():hdr,z,depth,vp,eye,{0,.7f,0});
#endif
            graph.addPass("tonemap",{rme::FrameGraph::read(toneSource),rme::FrameGraph::write(output)},[&](CommandList&){full(ldr,tonePipeline,toneGroup);});
            auto shown = output;
            shownTexture = ldr;
#ifdef RME_HAS_MMD
            if (!effects.empty())
            {
                float delta=float(worldFrame.simulationDelta);
                effectTime=float(worldFrame.world);
                for (auto &effect : effects)
                {
                    if (mmdRenderer)
                    {
                        rme::mmd::Effect::Object actor{mmdObjectName, mmdRenderer.get(), true};
                        effect->setScene(std::span(&actor, 1), vp, eye);
                    }
                    effect->setControlObjects(controls);
                    auto result = effect->addPasses(graph, shown, shownTexture, w, h, effectTime, delta);
                    shown = result.resource;
                    shownTexture = result.texture;
                }
            }
#endif
#ifdef RME_HAS_LIVE2D
            if (liveRenderer)
                liveRenderer->addPasses(graph, shown, shownTexture, w, h, false);
#endif
            if(mediumState.enabled){shown=volumeRenderer->addPass(graph,shown,shownTexture,z,depth,mediumTexture);shownTexture=mediumTexture;}
            if(spectrumState.enabled){
                if(spectrumSource!=shownTexture){if(spectrumGroup)d->destroy(spectrumGroup);Binding binding{0,shownTexture};spectrumGroup=d->createBindings(spectrumPipeline,std::span(&binding,1));spectrumSource=shownTexture;}
                auto graded=graph.importTexture("RS output",spectrumTexture,false);
                graph.addPass("Rendering Spectrum",{rme::FrameGraph::read(shown),rme::FrameGraph::write(graded)},[&](CommandList&){Rendering r;r.colors={{spectrumTexture}};c.beginRendering(r);c.setPipeline(spectrumPipeline);c.setBindings(spectrumGroup);auto constants=spectrumState.constants();c.setConstants(bytes(constants));c.draw(3);c.endRendering();});
                shown=graded;shownTexture=spectrumTexture;
            }
            // RollingAnime 3D + 2D: the exposed cel drawings over the finished 3D picture, unless
            // 赛璐璐吃撮影 put them in before the 撮影 pass already (see celsIntoPhoto above).
            if(celsOver3dNow&&!timeline.celsInPhoto){
                updateCelOverlay(false);
                graph.addPass("cels over 3D",{rme::FrameGraph::write(shown)},[&](CommandList&){c.transition(celOverlay,ResourceState::ShaderRead);Rendering r;r.colors={{shownTexture,{0,0,0,1},false}};c.beginRendering(r);c.setPipeline(avgPipeline);c.setBindings(celOverlayGroup);c.draw(3);c.endRendering();});
            }
            const rme::avg::MenuScreen*screen=menuMode==1?&menus.title:menuMode==2?&menus.pause:!playing&&menuPreview>=0?(menuPreview?&menus.pause:&menus.title):nullptr;
            bool storyShown=story&&!story->finished()&&!screen;
            bool hudShown=playing&&!screen&&!storyShown&&(!hudStatus.empty()||!hudBanner.empty());
            if((screen||storyShown||hudShown)&&w&&h){
                auto key=hudShown?(uint64_t(1)<<63)|hudRevision:(screen?menuRevision*16+uint64_t(screen==&menus.pause?2:1):0)^(storyShown?story->revision()<<20:0);
                if(key!=layerKey||avgW!=w||avgH!=h||avgHover!=avgDrawnHover){
                    auto image=hudShown?avgCanvas.drawHud(hudStatus,hudBanner,w,h):screen?avgCanvas.drawMenu(*screen,w,h,avgHover):avgCanvas.draw(story->view(),w,h,avgHover);avgChoices=image.choices;
                    auto texture=d->createTexture({w,h,1,1,Format::RGBA8,TextureUsage::Sampled,"AVG layer"},std::as_bytes(std::span(image.rgba)));
                    if(avgGroup)d->destroy(avgGroup);if(avgTexture)d->destroy(avgTexture);
                    avgTexture=texture;Binding binding{0,avgTexture};avgGroup=d->createBindings(avgPipeline,std::span(&binding,1));
                    layerKey=key;avgW=w;avgH=h;avgDrawnHover=avgHover;
                }
                graph.addPass("AVG layer",{rme::FrameGraph::write(shown)},[&](CommandList&){c.transition(avgTexture,ResourceState::ShaderRead);Rendering r;r.colors={{shownTexture,{0,0,0,1},false}};c.beginRendering(r);c.setPipeline(avgPipeline);c.setBindings(avgGroup);c.draw(3);c.endRendering();});
            }
            if(auto rectangle=preview->selectionRectangle()) {
                auto border=*rectangle;std::array<float,4> normalized{std::min(border[0],border[2]),std::min(border[1],border[3]),std::max(border[0],border[2]),std::max(border[1],border[3])};
                if(normalized[2]-normalized[0]>.001f&&normalized[3]-normalized[1]>.001f)graph.addPass("editor selection rectangle",{rme::FrameGraph::write(shown)},[&,normalized](CommandList&){Rendering r;r.colors={{shownTexture,{0,0,0,1},false}};c.beginRendering(r);c.setPipeline(selectionOverlay);c.setConstants(bytes(normalized));c.draw(6);c.endRendering();});
            }
            if (sampledTexture != shownTexture)
            {
                d->destroy(presentGroup);
                Binding binding{0, shownTexture};
                presentGroup = d->createBindings(presentPipeline, std::span(&binding, 1));
                sampledTexture = shownTexture;
            }
            graph.addPass("present", {rme::FrameGraph::read(shown), rme::FrameGraph::write(swap)},
                          [&](CommandList &) { full(f.color, presentPipeline, presentGroup); });
            graph.exportTexture(swap, ResourceState::Present);
            std::string error;
            if (!graph.compile(error))
                throw std::runtime_error(error);
            graph.execute(c);
            auto ticket = d->endFrame(f);
            if(animeExport.active&&!animeExport.cpu2d&&!playing)captureAnimeFrame(shownTexture,w,h);
            {auto now=std::chrono::steady_clock::now();rate.worst=std::max(rate.worst,std::chrono::duration<double,std::milli>(now-rate.last).count());rate.last=now;++rate.frames;}
            if(character)character->submitted(ticket);
            for(auto&a:actors)if(a.skin)a.skin->submitted(ticket);
            if(volumeRenderer)volumeRenderer->submitted(ticket);
            if (networkView) networkView->submitted(ticket);
#ifdef RME_HAS_PARTICLES
            if (sparks)
                sparks->submitted(ticket);
#endif
#ifdef RME_HAS_MMD
            if (mmdRenderer)
                mmdRenderer->submitted(ticket);
#endif
#ifdef RME_HAS_LIVE2D
            if (liveRenderer)
                liveRenderer->submitted(ticket);
#endif
            preview->present(shownTexture,w,h);
            if (++frame == limit||exitAfterCapture)
                break;
        }
        if(playing){if(!saveGame.empty())rme::runtime::saveSession(saveGame,sessionSnapshot());std::cout<<"[play] position="<<characterPosition.x<<','<<characterPosition.y<<','<<characterPosition.z<<" state="<<(character?int(character->motionState()):-1)<<std::endl;}
#ifdef RME_HAS_MONO
        gameScript.reset();
#endif
        runtimeWorld.clear();
        if(guiOptions.report)gui->report();
        if(clockOptions.report) {
            std::cout.precision(15);
            std::cout<<"[world-clock] world="<<worldFrame.world<<" real="<<worldFrame.real<<" tick="<<worldFrame.tick<<" dropped="<<worldClock.dropped()<<std::endl;
            if(networkClient){auto& sync=networkClient->clockStatus();std::cout<<"[clock-sync] samples="<<sync.samples<<" rtt="<<sync.rtt<<" offset="<<sync.offset<<" error="<<sync.error<<" scale="<<sync.scale<<std::endl;}
        }
        if (streamOptions.report) world.report();
        if (networkClient)
        {
            auto& stats = networkClient->statistics();
            std::cout << "[net-result] max_players=" << networkView->maxPlayersSeen()
                      << " snapshots=" << stats.snapshots << " rejected=" << stats.rejected << std::endl;
            networkClient->disconnect();
            for (unsigned i=0; i<500 && networkClient->connection()==rme::net::Connection::Disconnecting; ++i)
            {
                if (networkServer) networkServer->update(.002);
                networkClient->update(.002); Sleep(2);
            }
            std::cout << "[net] exit=" << rme::net::connectionName(networkClient->connection()) << std::endl;
            networkView.reset(); networkClient.reset(); networkServer.reset();
        }
        if(previewOptions.report)preview->report();
        preview.reset();
        if (!capture.empty())
        {
            auto rgba = d->readTexture(shownTexture);
            std::ofstream image(std::filesystem::u8path(capture), std::ios::binary);
            if (!image)
                throw std::runtime_error("cannot write capture");
            image << "P6\n" << width << ' ' << height << "\n255\n";
            for (size_t i = 0; i < rgba.size(); i += 4)
                image.write(reinterpret_cast<char *>(rgba.data() + i), 3);
            std::cout << "[RHI] captured " << capture << '\n';
        }
        if(!maskCapture.empty()){auto rgba=d->readTexture(scenePost->mask());std::ofstream file(std::filesystem::u8path(maskCapture),std::ios::binary);if(!file)throw std::runtime_error("cannot write AO mask");file<<"P6\n"<<(width+1)/2<<' '<<(height+1)/2<<"\n255\n";for(size_t i=0;i<rgba.size();i+=4)file.write(reinterpret_cast<const char*>(rgba.data()+i),3);if(!file)throw std::runtime_error("incomplete AO mask capture");std::cout<<"[mask] captured="<<maskCapture<<" green_code=6"<<std::endl;}
        d->graphicsQueue().waitIdle();
#ifdef RME_HAS_PARTICLES
        if (sparks)
            std::cout << "[sparks] ticks=" << sparks->ticks() << " capacity=" << sparksOptions.config.capacity << '\n';
        if (sparks && sparksOptions.config.reportMesh)
        {
            if (auto mesh = sparks->collisionSurface())
            {
                double area = 0;
                size_t degenerate = 0;
                for (auto &face : mesh->metrics())
                {
                    area += face.current.area;
                    degenerate += !face.current.nondegenerate;
                }
                std::cout << "[TM-AMTS] faces=" << mesh->metrics().size() << " bvh_nodes=" << mesh->gpuNodes().size()
                          << " area=" << area << " degenerate=" << degenerate << '\n';
            }
            auto data = sparks->readback();
            double hits = 0, limited = 0;
            for (auto &particle : data)
            {
                hits += particle.contact[0];
                limited += particle.contact[1];
            }
            std::cout << "[mesh-contact] retained_hits=" << hits << " conservative_limits=" << limited << '\n';
        }
        sparks.reset();
#endif
        auto errors = d->validationErrors();
        std::cout << "[RHI] frames=" << frame << " validationErrors=" << errors << '\n';
#ifdef RME_HAS_LIVE2D
        liveRenderer.reset();
        liveModel.reset();
#endif
#ifdef RME_HAS_MMD
        mmdRenderer.reset();
        objectEffect.reset();
        effects.clear();
#ifdef RME_HAS_MONO
        scriptEditor.reset();
#endif
        if(elasticOptions.report && mmdModel) if(auto s=mmdModel->elasticStatistics())
            std::cout << "[elastic-result] membrane_error="<<s->membraneError<<" curvature_error="<<s->curvatureError<<" penetration="<<s->penetration<<" contacts="<<s->contacts<<" capped="<<s->contactBudgetExceeded<<" ccd_limits="<<s->conservativeLimits<<" rest_filtered="<<s->restFiltered<<'\n';
#ifdef RME_HAS_MONO
        scriptPlugin.reset();
#endif
        mmdModel.reset();
#endif
        volumeRenderer.reset();d->destroy(mediumTexture);
        stacks.reset();
        gui.reset();
        world.cullingReport();
        if(character)std::cout<<"[skin-lod] base_triangles="<<character->baseTriangles()<<" triangles="<<character->triangles()<<" levels="<<character->lodLevels()<<std::endl;
        character.reset();scenePost.reset();
        world.shutdown();
        if(spectrumGroup)d->destroy(spectrumGroup);d->destroy(spectrumTexture);d->destroy(spectrumPipeline);
        d->destroy(selectionOverlay);
        d.reset();
        DestroyWindow(hwnd);
        return errors ? 1 : 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << '\n';
        if(projectLaunch&&!silentLaunch){int size=MultiByteToWideChar(CP_UTF8,0,e.what(),-1,nullptr,0);std::wstring message(size_t(size),L'\0');MultiByteToWideChar(CP_UTF8,0,e.what(),-1,message.data(),size);MessageBoxW(nullptr,message.c_str(),L"RME 项目打开失败",MB_OK|MB_ICONERROR);}
        return 1;
    }
}
