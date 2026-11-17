#include "rme/platform/PreviewWindow.hpp"
#include "rme/platform/ControlGui.hpp"
#include "rme/editor/EditorAssets.hpp"
#include "rme/io/AtomicFile.hpp"
#include <map>
#include <iomanip>
#include "rme/net/NetworkView.hpp"
#include "rme/physics/ElasticSurface.hpp"
#define NOMINMAX
#ifdef RME_HAS_PARTICLES
#include "rme/particles/Sparks.hpp"
#endif
#ifdef RME_HAS_MONO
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
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <unordered_map>
#include <windows.h>
using namespace rme::rhi;
std::vector<uint8_t> shader(const char *name, const char *stage, Backend backend)
{
    std::ifstream f(std::string(RME_RHI_SHADER_DIR) + "/" + name + "." + stage +
                        (backend == Backend::Vulkan ? ".vk" : ".dx"),
                    std::ios::binary);
    if (!f)
        throw std::runtime_error("missing RHI shader");
    return {std::istreambuf_iterator<char>(f), {}};
}
struct PC
{
    float mvp[16]{};
    float tint[4]{1, 1, 1, 1}, eye[4]{}, material[4]{0, .6f, 0, 0};
};
struct Draw
{
    Buffer vertex, index;
    BindingGroup binding;
    uint32_t first = 0, count = 0;
    PC pc;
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
        std::vector<Draw> draws;
        std::vector<Buffer> buffers;
        std::vector<Texture> textures;
        std::vector<BindingGroup> bindings;
    };
    RenderDevice& d;
    Batch base;
    std::unordered_map<std::string,Batch> edited;
    std::unordered_map<std::string,rme::stream::Asset> sources;
    std::string selectedModel;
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
public:
    Pipeline pipeline;
    Texture white;
    std::vector<rme::AABB> colliders;
    Scene(RenderDevice &device) : d(device)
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
        std::vector<uint8_t> w(16, 255);
        white = d.createTexture({2, 2, 1, 1, Format::RGBA8, TextureUsage::Sampled, "white"}, bytes(w));
    }
    void add(Batch& out,const rme::ImportedModel &m,const std::vector<rme::TxdTexture> &images,
             bool toon=false,float metallic=0,float roughness=.6f)
    {
        if (m.mesh.vertices.empty() || m.mesh.triangles.empty())
            return;
        std::vector<uint32_t> indices;
        for (auto &t : m.mesh.triangles)
            indices.insert(indices.end(), {t.a, t.b, t.c});
        auto vb = d.createBuffer(
            {m.mesh.vertices.size() * sizeof(rme::Vertex), BufferUsage::Vertex, Memory::DeviceLocal, "scene vertices"},
            bytes(m.mesh.vertices));
        out.buffers.push_back(vb);
        auto ib = d.createBuffer({indices.size() * 4, BufferUsage::Index, Memory::DeviceLocal, "scene indices"},
                                 bytes(indices));
        out.buffers.push_back(ib);
        std::unordered_map<std::string, BindingGroup> groups;
        auto surfaces = m.surfaces;
        if (surfaces.empty())
            surfaces.push_back({0, uint32_t(indices.size()), ""});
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
                Binding b{0, texture};
                group = d.createBindings(pipeline, std::span(&b, 1));
                out.bindings.push_back(group);
                groups[name] = group;
            }
            Draw draw{vb, ib, group, s.firstIndex, s.indexCount};
            draw.pc.tint[0] = s.color.r;
            draw.pc.tint[1] = s.color.g;
            draw.pc.tint[2] = s.color.b;
            draw.pc.material[0] = metallic;
            draw.pc.material[1] = roughness;
            draw.pc.material[2] = toon ? 1.f : 0.f;
            out.draws.push_back(draw);
        }
    }

    ~Scene() { shutdown(); }
    void shutdown() {
        if(closed)return;closed=true;
        stream.reset(); // Join CPU work before destroying its captured scene data.
        for(auto& [_,b]:resident)release(b);resident.clear();release(base);
        for(auto&[_,batch]:edited)release(batch);edited.clear();sources.clear();
        d.destroy(white);d.destroy(pipeline);
    }
    void load(const std::string& path,rme::stream::Options options) {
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
    void importModel(const std::string& path) {
        auto data=rme::editor::loadModel(path);Batch batch;
        try {add(batch,data.model,data.images,data.toon,data.metallic,data.roughness);}
        catch(...){release(batch);throw;}
        d.graphicsQueue().waitIdle();if(edited.contains(path))release(edited.at(path));
        edited[path]=std::move(batch);sources[path]=std::move(data);selectedModel=path;
    }
    void material(const rme::editor::Material& material) {
        if(selectedModel.empty())throw std::runtime_error("请先在 Assets 加载静态模型");
        material.validate();auto data=sources.at(selectedModel);data.metallic=material.metallic;data.roughness=material.roughness;
        if(data.model.surfaces.empty())data.model.surfaces.push_back({0,uint32_t(data.model.mesh.triangles.size()*3),""});
        for(auto& surface:data.model.surfaces){surface.color={material.color[0],material.color[1],material.color[2],material.color[3]};surface.texture=material.texture;}
        data.images.clear();if(!material.texture.empty()){auto tex=rme::editor::loadTexture(material.texture);tex.name=material.texture;data.images.push_back(std::move(tex));}
        Batch batch;try{add(batch,data.model,data.images,data.toon,data.metallic,data.roughness);}catch(...){release(batch);throw;}
        d.graphicsQueue().waitIdle();release(edited.at(selectedModel));edited[selectedModel]=std::move(batch);
    }
    void prepare(GraphicsCommandList& c) {
        auto batch=[&](Batch& b){for(auto& draw:b.draws){c.transition(draw.vertex,BufferState::Vertex);c.transition(draw.index,BufferState::Index);}};
        batch(base);for(auto&[_,b]:resident)batch(b);for(auto&[_,b]:edited)batch(b);
    }
    void render(GraphicsCommandList& c,const float* vp,rme::Vec3 eye) {
        c.setPipeline(pipeline);
        auto batch=[&](Batch& b){for(auto& draw:b.draws) {
            std::copy(vp,vp+16,draw.pc.mvp);draw.pc.eye[0]=eye.x;draw.pc.eye[1]=eye.y;draw.pc.eye[2]=eye.z;
            c.setBindings(draw.binding);c.setConstants(bytes(draw.pc));c.setVertexBuffer(draw.vertex,sizeof(rme::Vertex));
            c.setIndexBuffer(draw.index);c.drawIndexed(draw.count,1,draw.first);
        }};
        batch(base);for(auto&[_,b]:resident)batch(b);for(auto&[_,b]:edited)batch(b);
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
    try
    {
        Backend backend = Backend::Vulkan;
        rme::stream::Options streamOptions;
        rme::time::Options clockOptions;
        rme::gui::Options guiOptions;
        rme::net::Options networkOptions;
        rme::net::MoveInput scriptedInput;
        bool networkScripted = false, networkFreeCamera = false;
        auto previewOptions=rme::preview::Options{};
        rme::physics::tmamts::ElasticOptions elasticOptions;
#ifdef RME_HAS_PARTICLES
        rme::particles::Options sparksOptions;
        sparksOptions.config.origin = {2.0f, .05f, 2.5f};
#endif
        bool validation = false, hidden = false;
        uint32_t limit = 0;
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
            else if (a != "--backend=vulkan")
                throw std::invalid_argument("unknown argument: " + a);
        }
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
        if(!guiOptions.project.empty())guiOptions.project=absoluteUtf8(guiOptions.project);
        std::filesystem::current_path(std::string(RME_SOURCE_DIR) + "/vulkan");
        WNDCLASSW wc{};
        wc.lpfnWndProc = windowProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"RME_Common_RHI";
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        RegisterClassW(&wc);
        RECT rect{0, 0, 1280, 720};
        AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);
        auto hwnd =
            CreateWindowW(wc.lpszClassName, backend == Backend::D3D12 ? L"RME RHI — D3D12" : L"RME RHI — Vulkan",
                          WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left,
                          rect.bottom - rect.top, nullptr, nullptr, wc.hInstance, nullptr);
        if (!hwnd)
            throw std::runtime_error("CreateWindow failed");
        if(networkOptions.enabled&&!networkOptions.host&&clockOptions.overridden)throw std::invalid_argument("client world time is controlled by the server");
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
            liveRenderer = std::make_unique<rme::live2d::Renderer>(*d, *liveModel, RME_RHI_SHADER_DIR);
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
            mmdRenderer = std::make_unique<rme::mmd::Renderer>(*d, *mmdModel, RME_RHI_SHADER_DIR);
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
            std::make_unique<rme::script::ScriptEditor>(hwnd, mmdModel.get(), showScriptEditor && !hidden);
        if (!scriptSource.empty())
            scriptEditor->open(scriptSource);
        if (!scriptAssembly.empty())
            scriptEditor->loadAssembly(scriptAssembly);
#endif
        Scene world(*d);
        world.load(scene, streamOptions);
        std::unique_ptr<rme::net::Server> networkServer;
        std::unique_ptr<rme::net::Client> networkClient;
        std::unique_ptr<rme::net::View> networkView;
        if (networkOptions.enabled)
        {
            auto networkWorld = rme::net::loadWorld(scene);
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
            sparks = std::make_unique<rme::particles::Sparks>(*d, sparksOptions.config, RME_RHI_SHADER_DIR,
                                                              Format::RGBA8, world.colliders);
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
            pd.depthWrite = pd.depthTest = false;
            pd.bindings = {{0, BindingType::Texture}, {8, BindingType::Sampler, {Filter::Linear, Address::Clamp}}};
            return d->createPipeline(pd);
        };
        auto tonePipeline = post("tonemap", Format::RGBA8), presentPipeline = post("fullscreen", d->backbufferFormat());
        Texture hdr{}, depth{}, ldr{}, shownTexture{}, sampledTexture{};
        float effectTime = 0;
        BindingGroup toneGroup{}, presentGroup{};
        uint32_t width = 0, height = 0, frame = 0;
        rme::preview::OrbitCamera orbit(previewOptions.camera);
        auto preview=std::make_unique<rme::preview::Window>(*d,hwnd,orbit,previewOptions,RME_RHI_SHADER_DIR,hidden);
        preview->setGameplayControls(networkOptions.enabled);
        auto targets = [&](uint32_t w, uint32_t h) {
            if (hdr)
            {

                d->graphicsQueue().waitIdle();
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
            depth = d->createTexture({w, h, 1, 1, Format::Depth32, TextureUsage::Depth, "scene depth"});
            ldr = d->createTexture({w, h, 1, 1, Format::RGBA8,
                                    TextureUsage::Color | TextureUsage::Sampled | TextureUsage::CopySource,
                                    "tonemapped"});
            Binding b{0, hdr};
            toneGroup = d->createBindings(tonePipeline, std::span(&b, 1));
            b.texture = ldr;
            presentGroup = d->createBindings(presentPipeline, std::span(&b, 1));
            sampledTexture = ldr;
        };
        targets(1280, 720);
        bool quit = false;
        rme::time::MonotonicTimer monotonic;
        rme::time::WorldClock worldClock(clockOptions.start,clockOptions.scale);
        rme::time::Frame worldFrame;
        auto networkState = rme::net::Connection::Connecting;
        double networkReport = 0;
        std::vector<rme::net::PlayerState> networkPlayers;
        auto gui=std::make_unique<rme::gui::Window>(hwnd,guiOptions,hidden);
        std::unique_ptr<rme::editor::Project> editorProject;
        rme::editor::Clip motionClip;
        double motionTime=0;bool motionPlaying=true;
        std::string editorModelName=mmdAsset,pluginState="未启用外部插件";
        std::string activePlugin;
        std::map<unsigned,std::optional<std::array<float,4>>> priorBoneRotations;
#ifdef RME_HAS_MONO
        std::unique_ptr<rme::script::ScriptSession> scriptPlugin;
#endif
        auto project=[&]() -> rme::editor::Project& {
            if(!editorProject)editorProject=std::make_unique<rme::editor::Project>(guiOptions.project.empty()?std::string(RME_SOURCE_DIR)+"/out/editor_project":guiOptions.project);
            return *editorProject;
        };
        auto refreshEditor=[&]() {
            rme::gui::Content content;auto& p=project();content.root=p.root();content.assets=p.assets();content.files=p.files();content.plugins=p.plugins();content.keys=motionClip.keys;
#ifdef RME_HAS_MMD
            if(mmdModel)content.bones=mmdModel->boneNames();
#endif
            gui->content(content);
        };
        if(guiOptions.enabled)refreshEditor();
        auto restoreBones=[&](){
#ifdef RME_HAS_MMD
            if(mmdModel)for(auto&[bone,old]:priorBoneRotations){if(old)mmdModel->setBoneRotation(bone,*old);else mmdModel->clearBoneRotation(bone);}
#endif
            priorBoneRotations.clear();
        };
        auto applyClip=[&](){
#ifdef RME_HAS_MMD
            if(!mmdModel)return;
            for(auto& k:motionClip.sample(motionTime)) {
                if(k.bone>=mmdModel->statistics().bones)throw std::invalid_argument("动作骨骼编号超出模型范围");
                if(!priorBoneRotations.contains(k.bone))priorBoneRotations[k.bone]=mmdModel->boneRotationOverride(k.bone);
                float x=k.euler[0]*3.14159265f/360,y=k.euler[1]*3.14159265f/360,z=k.euler[2]*3.14159265f/360;
                float sx=std::sin(x),cx=std::cos(x),sy=std::sin(y),cy=std::cos(y),sz=std::sin(z),cz=std::cos(z);
                mmdModel->setBoneRotation(k.bone,{sx*cy*cz-cx*sy*sz,cx*sy*cz+sx*cy*sz,cx*cy*sz-sx*sy*cz,cx*cy*cz+sx*sy*sz});
            }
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
            project().import(path);refreshEditor();std::cout<<"[editor-motion] loaded="<<path<<std::endl;
#else
            throw std::runtime_error("此构建未启用 MMD");
#endif
        };
        auto loadEditorAsset=[&](const std::string&path){
            auto ext=lower(rme::editor::utf8(std::filesystem::u8path(path).extension()));
            if(ext==".mtl"||ext==".rmemat"){auto m=rme::editor::readMaterial(path);gui->material(m);std::cout<<"[editor-material] imported="<<path<<std::endl;}
            else if(ext==".vmd"||ext==".vpd"||ext==".rmeanim"){loadEditorMotion(path);return;}
            else if(ext==".pmx"||ext==".pmd") {
#ifdef RME_HAS_MMD
                auto model=std::make_unique<rme::mmd::Model>(path);model->place({0,0,0},2.4f);
                auto renderer=std::make_unique<rme::mmd::Renderer>(*d,*model,RME_RHI_SHADER_DIR);
                d->graphicsQueue().waitIdle();
#ifdef RME_HAS_MONO
                scriptPlugin.reset();scriptEditor.reset();activePlugin.clear();pluginState="模型已更换；脚本插件已停止";
#endif
                restoreBones();mmdRenderer.reset();mmdModel=std::move(model);mmdRenderer=std::move(renderer);
                controls=std::make_shared<rme::mmd::ControlObjects>();mmdObjectName=rme::editor::utf8(std::filesystem::u8path(path).filename());controls->bindModel(mmdObjectName,*mmdModel);
                if(controllerModel)controls->bindModel(rme::editor::utf8(std::filesystem::u8path(controller).filename()),*controllerModel);
                if(objectEffect){objectEffect->setControlObjects(controls,mmdObjectName);mmdRenderer->setEffect(objectEffect.get());}
                motionClip={};motionTime=0;motionPlaying=true;editorModelName=path;
#ifdef RME_HAS_MONO
                scriptEditor=std::make_unique<rme::script::ScriptEditor>(hwnd,mmdModel.get(),false);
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
            else {world.importModel(path);orbit.follow({0,1,0});std::cout<<"[editor-model] loaded="<<path<<std::endl;}
            project().import(path);refreshEditor();
        };
        auto rebuildSparks=[&](){
#ifdef RME_HAS_PARTICLES
            sparksOptions.config.validate();std::unique_ptr<rme::particles::Sparks> candidate;
            if(sparksOptions.enabled){candidate=std::make_unique<rme::particles::Sparks>(*d,sparksOptions.config,RME_RHI_SHADER_DIR,Format::RGBA8,world.colliders);
#ifdef RME_HAS_MMD
                if(mmdModel&&sparksOptions.config.meshCollision)candidate->setCollisionMesh(mmdModel->vertices(),mmdModel->indices());
#endif
            }
            d->graphicsQueue().waitIdle();sparks=std::move(candidate);
            std::cout<<"[editor-particles] enabled="<<sparksOptions.enabled<<" rate="<<sparksOptions.config.rate<<std::endl;
#else
            throw std::runtime_error("此构建未启用 GPU 粒子");
#endif
        };
        auto editorAction=[&](const rme::gui::Action&action){
            using A=rme::gui::ActionType;
            if(action.type==A::RefreshProject)refreshEditor();
            else if(action.type==A::ImportAsset||action.type==A::LoadAsset)loadEditorAsset(action.text);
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
                auto plugins=project().plugins();auto index=size_t(action.value);if(index>=plugins.size())throw std::invalid_argument("插件列表已变，请刷新");auto& plugin=plugins[index];bool enable=action.type==A::EnablePlugin;
                if(plugin.kind=="particles"){
#ifdef RME_HAS_PARTICLES
                    sparksOptions.enabled=enable;rebuildSparks();
#else
                    throw std::runtime_error("粒子模块不可用");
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
            }
            else if(action.type==A::InstallPlugin){
                namespace fs=std::filesystem;auto source=fs::weakly_canonical(fs::absolute(fs::u8path(action.text)));if(!fs::is_regular_file(source))throw std::invalid_argument("插件文件不存在");
                auto extension=lower(rme::editor::utf8(source.extension()));std::string name=rme::editor::utf8(source.stem());fs::path entry=source;
                if(extension==".rmeplugin"){std::ifstream f(source);std::string k,value,kind;while(f>>k){f>>std::quoted(value);if(k=="entry")entry=source.parent_path()/fs::u8path(value);else if(k=="name")name=value;else if(k=="kind")kind=value;}if(kind!="mono")throw std::invalid_argument("外部插件目前支持 kind mono");}
                else if(extension!=".cs")throw std::invalid_argument("插件安装支持 .cs 或 .rmeplugin");
                auto e=lower(rme::editor::utf8(entry.extension()));if((e!=".cs"&&e!=".dll")||!fs::is_regular_file(entry))throw std::invalid_argument("无效插件入口");
                auto folder=fs::u8path(project().path("Plugins/"+rme::editor::utf8(source.stem())));if(fs::exists(folder)||fs::exists(folder.parent_path()/(source.stem().wstring()+L".rmeplugin")))throw std::invalid_argument("同名插件已经安装");fs::create_directories(folder);
                fs::copy_file(entry,folder/entry.filename());std::ostringstream manifest;manifest<<"name "<<std::quoted(name)<<"\nkind mono\nentry "<<std::quoted(rme::editor::utf8(folder.filename()/entry.filename()))<<'\n';
                if(!rme::writeTextAtomically(rme::editor::utf8(folder.parent_path()/(source.stem().wstring()+L".rmeplugin")),manifest.str()))throw std::runtime_error("插件清单保存失败");
                refreshEditor();std::cout<<"[editor-plugin] installed="<<name<<std::endl;
            }
            else return false;
            return true;
        };

        bool leaveRequested=false;
        double leaveStarted=0,guiNextStatus=0;
        auto startSession=[&](rme::net::Address address,bool hosting) {
            if(networkServer||(networkClient&&networkClient->connection()!=rme::net::Connection::Disconnected&&networkClient->connection()!=rme::net::Connection::Failed))
                throw std::runtime_error("请先断开现有会话");
            auto networkWorld=rme::net::loadWorld(scene);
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
        while (!quit)
        {
            MSG message;
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
            {
                if (message.message == WM_QUIT)
                    quit = true;
                if(gui->message(&message))continue;
#ifdef RME_HAS_MONO
                if (scriptEditor->message(&message))
                    continue;
#endif
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            if (quit || GetForegroundWindow() == hwnd && (GetAsyncKeyState(VK_ESCAPE) & 0x8000))
                break;
            const double realDelta=monotonic.sample();
            float dt=float(realDelta);
            preview->updateKeys(dt);
            for(auto& action:gui->takeActions())try {
                guiNextStatus=0;
                using A=rme::gui::ActionType;
                if(editorAction(action)) {gui->feedback("编辑操作已完成");continue;}
                if(action.type==A::TimeScale) {
                    if(networkServer)networkServer->setTimeScale(action.value);
                    else if(networkClient&&networkOptions.enabled)throw std::runtime_error("时间由服务器控制");
                    else worldClock.setScale(action.value);
                    std::cout<<"[gui-action] scale="<<action.value<<std::endl;
                }
                else if(action.type==A::StreamRange){world.setStreamRange(float(action.value),float(action.second));std::cout<<"[gui-action] range="<<action.value<<','<<action.second<<std::endl;}
                else if(action.type==A::ResetCamera){orbit.reset();std::cout<<"[gui-action] camera-reset"<<std::endl;}
                else if(action.type==A::TogglePreview){preview->toggle();std::cout<<"[gui-action] preview"<<std::endl;}
                else if(action.type==A::Join||action.type==A::Host)startSession(rme::net::parseAddress(action.text,action.type==A::Host),action.type==A::Host);
                else if(action.type==A::Leave){if(networkClient)networkClient->disconnect();leaveRequested=true;leaveStarted=worldClock.realSeconds();}
                gui->feedback("操作已提交");
            }catch(const std::exception&e){gui->feedback(e.what(),true);std::cerr<<"[gui-error] "<<e.what()<<std::endl;}
            if (networkClient)
            {
                rme::net::MoveInput movement;
                if (networkScripted) movement = scriptedInput;
                else if (preview->focused())
                {
                    auto down = [](int key) { return GetAsyncKeyState(key) & 0x8000 ? 1.f : 0.f; };
                    const auto& pad = preview->gamepadState();
                    float x = down('D') - down('A') + pad.left.x;
                    float z = down('W') - down('S') + pad.left.y;
                    auto forward = orbit.state().target - orbit.eye(); forward.y = 0; forward = rme::normalize(forward);
                    auto right = rme::cross(forward, {0,1,0});
                    auto direction = forward*z + right*x;
                    float scale = std::max(1.f, rme::length(direction));
                    movement = {direction.x/scale, direction.z/scale, down(VK_SHIFT) > .5f};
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
            if(networkClient && networkClient->connection()==rme::net::Connection::Connected)
                worldFrame=worldClock.follow(realDelta,networkClient->worldSeconds());
            else worldFrame=worldClock.advance(realDelta,limit?std::optional<double>(1./60):std::nullopt);
            world.update(orbit.state().target,worldFrame,networkClient?networkClient->clockStatus().rtt*.5:0);
            for(unsigned tick=0;tick<worldFrame.steps;++tick)
            {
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
            if (w != width || h != height)
            {
                d->resize(w, h);
                targets(w, h);
            }
            auto eye=orbit.eye();const auto& view=orbit.state();
            rme::Camera camera(eye,view.target,{0,1,0},view.fov,float(w)/h,.05f,1500);
            float vp[16];
            camera.viewProj(vp);
            auto f = d->beginFrame();
            if (!f)
            {
                d->resize(w, h);
                continue;
            }
            auto &c = *f.commands;
            world.prepare(c);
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
            graph.addPass("scene",
                          {rme::FrameGraph::write(sceneColor), rme::FrameGraph::write(z, ResourceState::DepthWrite)},
                          [&](CommandList &) {
                              Rendering r;
                              r.colors = {{hdr, {.23f, .38f, .64f, 1}}};
                              r.depth = depth;
                              c.beginRendering(r);
                              world.render(c, vp, eye);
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
            graph.addPass("tonemap", {rme::FrameGraph::read(sceneColor), rme::FrameGraph::write(output)},
                          [&](CommandList &) { full(ldr, tonePipeline, toneGroup); });
#ifdef RME_HAS_MMD
            if (mmdRenderer)
                mmdRenderer->addPasses(graph, output, ldr, z, depth, vp, eye);
#endif
#ifdef RME_HAS_PARTICLES
            if (sparks)
                sparks->addPasses(graph, output, ldr, z, depth, vp, eye, {0, .7f, 0});
#endif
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
            if (++frame == limit)
                break;
        }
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
            std::ofstream image(capture, std::ios::binary);
            if (!image)
                throw std::runtime_error("cannot write capture");
            image << "P6\n" << width << ' ' << height << "\n255\n";
            for (size_t i = 0; i < rgba.size(); i += 4)
                image.write(reinterpret_cast<char *>(rgba.data() + i), 3);
            std::cout << "[RHI] captured " << capture << '\n';
        }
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
        mmdModel.reset();
#endif
#ifdef RME_HAS_MONO
        scriptPlugin.reset();
#endif
        gui.reset();
        world.shutdown();
        d.reset();
        DestroyWindow(hwnd);
        return errors ? 1 : 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
