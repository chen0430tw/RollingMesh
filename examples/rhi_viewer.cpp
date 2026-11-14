#define NOMINMAX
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
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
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
    RenderDevice &d;

  public:
    Pipeline pipeline;
    Texture white;
    std::vector<Draw> draws;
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
    void add(const rme::ImportedModel &m, const std::vector<rme::TxdTexture> &images, bool toon = false,
             float metallic = 0, float roughness = .6f)
    {
        if (m.mesh.vertices.empty() || m.mesh.triangles.empty())
            return;
        std::vector<uint32_t> indices;
        for (auto &t : m.mesh.triangles)
            indices.insert(indices.end(), {t.a, t.b, t.c});
        auto vb = d.createBuffer(
            {m.mesh.vertices.size() * sizeof(rme::Vertex), BufferUsage::Vertex, Memory::DeviceLocal, "scene vertices"},
            bytes(m.mesh.vertices));
        auto ib = d.createBuffer({indices.size() * 4, BufferUsage::Index, Memory::DeviceLocal, "scene indices"},
                                 bytes(indices));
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
                        break;
                    }
                Binding b{0, texture};
                group = d.createBindings(pipeline, std::span(&b, 1));
                groups[name] = group;
            }
            Draw draw{vb, ib, group, s.firstIndex, s.indexCount};
            draw.pc.tint[0] = s.color.r;
            draw.pc.tint[1] = s.color.g;
            draw.pc.tint[2] = s.color.b;
            draw.pc.material[0] = metallic;
            draw.pc.material[1] = roughness;
            draw.pc.material[2] = toon ? 1.f : 0.f;
            draws.push_back(draw);
        }
    }
    void load(const std::string &path)
    {
        rme::Level level;
        if (!rme::loadScene(path, level))
            throw std::runtime_error("cannot load scene: " + path);
        rme::ImportedModel base;
        base.mesh = level.renderMesh;
        add(base, {});
        for (auto &pp : level.props)
        {
            rme::ImportedModel m = pp.gimi ? rme::loadGimi(pp.dff) : rme::loadDffModel(pp.dff);
            if (m.mesh.vertices.empty())
                continue;
            // Attach wheels at the car's "wheel" dummy frames, instancing the sibling
            // wheel model (GTA cars carry only wheel dummies; the wheel mesh is separate).
            if (!pp.gimi)
            {
                std::string dir = pp.dff.substr(0, pp.dff.find_last_of("/\\") + 1);
                rme::ImportedModel wheel =
                    rme::loadDffModel(dir + "wheels.dff", "wheel_classic_l0"); // one stock wheel (high-LOD)
                if (wheel.mesh.vertices.empty())
                    wheel = rme::loadDffModel(dir + "nowheel.DFF");
                int nw = 0;
                if (!wheel.mesh.vertices.empty())
                {
                    rme::AABB wb = rme::meshAABB(wheel.mesh);
                    rme::Vec3 wc = (wb.mn + wb.mx) * 0.5f;
                    float wr = std::max(wb.mx.y - wb.mn.y, wb.mx.z - wb.mn.z) * 0.5f;
                    float ws = (wr > 1e-4f) ? 0.34f / wr : 1.0f; // target ~0.34u wheel radius
                    for (const auto &fr : m.frames)
                    {
                        std::string ln = fr.name;
                        for (char &c : ln)
                            c = char(std::tolower((unsigned char)c));
                        if (ln.find("wheel") == std::string::npos)
                            continue;
                        uint32_t base = uint32_t(m.mesh.vertices.size());
                        for (auto v : wheel.mesh.vertices)
                        {
                            rme::Vec3 p = (v.position - wc) * ws; // centered + scaled (Y-up)
                            rme::Vec3 pz{p.x, -p.z, p.y};         // Y-up -> Z-up
                            rme::Vec3 wz = fr.rx * pz.x + fr.ry * pz.y + fr.rz * pz.z + fr.pos; // dummy world (Z-up)
                            v.position = {wz.x, wz.z, -wz.y};                                   // Z-up -> Y-up
                            // rotate the normal too (no translation)
                            rme::Vec3 n = v.normal, nz{n.x, -n.z, n.y};
                            rme::Vec3 nw = fr.rx * nz.x + fr.ry * nz.y + fr.rz * nz.z;
                            v.normal = {nw.x, nw.z, -nw.y};
                            m.mesh.vertices.push_back(v);
                        }
                        // keep the wheel's own surfaces (rim / tread) + texture names (T_Wheel_*).
                        for (const auto &wsf : wheel.surfaces)
                        {
                            uint32_t first = uint32_t(m.mesh.triangles.size()) * 3;
                            uint32_t t0 = wsf.firstIndex / 3, tn = wsf.indexCount / 3;
                            for (uint32_t k = t0; k < t0 + tn && k < wheel.mesh.triangles.size(); ++k)
                            {
                                const auto &t = wheel.mesh.triangles[k];
                                m.mesh.triangles.push_back({t.a + base, t.b + base, t.c + base, 0});
                            }
                            m.surfaces.push_back({first, wsf.indexCount, wsf.texture});
                        }
                        ++nw;
                    }
                }
                std::printf("[prop] %s: %d wheels attached at dummies\n", pp.dff.c_str(), nw);
            }

            if (pp.yaw != 0)
            {
                float cy = std::cos(pp.yaw), sy = std::sin(pp.yaw);
                for (auto &v : m.mesh.vertices)
                {
                    auto p = v.position, n = v.normal;
                    v.position = {cy * p.x + sy * p.z, p.y, -sy * p.x + cy * p.z};
                    v.normal = {cy * n.x + sy * n.z, n.y, -sy * n.x + cy * n.z};
                }
            }
            rme::Mesh placed;
            rme::appendModelOnFloor(placed, m.mesh, pp.pos, pp.fit, {1, 1, 1, 1});
            m.mesh = std::move(placed);
            std::vector<rme::TxdTexture> images;
            auto dir = pp.dff.substr(0, pp.dff.find_last_of("/\\") + 1);
            if (pp.gimi)
            {
                for (auto &s : m.surfaces)
                {
                    if (s.texture.empty())
                        continue;
                    auto t = rme::loadDds(dir + s.texture);
                    t.name = s.texture;
                    images.push_back(std::move(t));
                }
            }
            else
            {
                images = rme::loadTxd(pp.txd);
                auto wheels = rme::loadTxd(dir + "wheels.TXD");
                images.insert(images.end(), std::make_move_iterator(wheels.begin()),
                              std::make_move_iterator(wheels.end()));
            }
            add(m, images, pp.gimi, pp.metallic, pp.roughness);
        }
        std::cout << "[RHI] " << draws.size() << " material draws loaded\n";
    }
    void prepare(GraphicsCommandList &c)
    {
        for (auto &draw : draws)
        {
            c.transition(draw.vertex, BufferState::Vertex);
            c.transition(draw.index, BufferState::Index);
        }
    }
    void render(GraphicsCommandList &c, const float *vp, rme::Vec3 eye)
    {
        c.setPipeline(pipeline);
        for (auto &draw : draws)
        {
            std::copy(vp, vp + 16, draw.pc.mvp);
            draw.pc.eye[0] = eye.x;
            draw.pc.eye[1] = eye.y;
            draw.pc.eye[2] = eye.z;
            c.setBindings(draw.binding);
            c.setConstants(bytes(draw.pc));
            c.setVertexBuffer(draw.vertex, sizeof(rme::Vertex));
            c.setIndexBuffer(draw.index);
            c.drawIndexed(draw.count, 1, draw.first);
        }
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
int main(int argc, char **argv)
{
    try
    {
        Backend backend = Backend::Vulkan;
        bool validation = false, hidden = false;
        uint32_t limit = 0;
        std::string capture, scene = "scenes/mini.rmscene", live2d, mmdAsset, mmdMotion, materialFx;
        std::vector<std::string> mmeFiles;
        bool defaultMmd = false;
        for (int i = 1; i < argc; ++i)
        {
            std::string a = argv[i];
            if (a == "--backend=d3d12")
                backend = Backend::D3D12;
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
            else if (a == "--mme")
                mmeFiles.push_back(std::string(RME_MME_EFFECT_DIR) + "/cinematic/effect.rmefx");
            else if (a.rfind("--mme=", 0) == 0)
                mmeFiles.push_back(std::filesystem::absolute(std::filesystem::u8path(a.substr(6))).string());
            else if (a == "--material-fx")
                materialFx = std::string(RME_MME_EFFECT_DIR) + "/rim_toon/effect.rmefx";
            else if (a.rfind("--material-fx=", 0) == 0)
                materialFx = std::filesystem::absolute(std::filesystem::u8path(a.substr(14))).string();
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
        if (!hidden)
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
            mmdModel->place({4.3f, 0, 4.f}, 2.4f);
            if (mmdMotion.empty() && defaultMmd)
                mmdMotion = std::string(RME_MMD_ASSET_DIR) + "/motion/01_happy.vmd";
            if (!mmdMotion.empty() && mmdMotion != "none")
                mmdModel->loadMotion(mmdMotion);
            mmdRenderer = std::make_unique<rme::mmd::Renderer>(*d, *mmdModel, RME_RHI_SHADER_DIR);
            if (objectEffect)
                mmdRenderer->setEffect(objectEffect.get());
            std::cout << "[MMD asset credit] CG-CA Gene (c) 2023 by Nagoya Institute of Technology, Moonshot R&D Goal "
                         "1 Avatar Symbiotic Society (default sample only)\n";
        }
#endif
        Scene world(*d);
        world.load(scene);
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
        float yaw = .78f, pitch = .51f, distance = 12;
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
        auto previous = std::chrono::steady_clock::now();
        while (!quit)
        {
            MSG message;
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
            {
                if (message.message == WM_QUIT)
                    quit = true;
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            if (quit || GetAsyncKeyState(VK_ESCAPE) & 0x8000)
                break;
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
            auto now = std::chrono::steady_clock::now();
            float dt = std::chrono::duration<float>(now - previous).count();
            previous = now;
            if (GetForegroundWindow() == hwnd)
            {
                if (GetAsyncKeyState(VK_LEFT) & 0x8000)
                    yaw -= dt;
                if (GetAsyncKeyState(VK_RIGHT) & 0x8000)
                    yaw += dt;
                if (GetAsyncKeyState(VK_UP) & 0x8000)
                    pitch = std::min(pitch + dt, 1.4f);
                if (GetAsyncKeyState(VK_DOWN) & 0x8000)
                    pitch = std::max(pitch - dt, .05f);
                if (GetAsyncKeyState('W') & 0x8000)
                    distance = std::max(2.f, distance - dt * 4);
                if (GetAsyncKeyState('S') & 0x8000)
                    distance = std::min(25.f, distance + dt * 4);
            }
            rme::Vec3 eye{std::sin(yaw) * distance * std::cos(pitch), 1 + distance * std::sin(pitch),
                          std::cos(yaw) * distance * std::cos(pitch)};
            rme::Camera camera(eye, {0, .7f, 0}, {0, 1, 0}, 1.04719755f, float(w) / h, .05f, 100);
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
#ifdef RME_HAS_MMD
            if (mmdRenderer)
            {
                mmdModel->advance(limit ? 1.f / 60 : std::min(dt, .05f));
                mmdRenderer->prepare(c);
            }
#endif
#ifdef RME_HAS_LIVE2D
            if (liveRenderer)
            {
                liveModel->update(limit ? 1.f / 60 : std::min(dt, .05f));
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
            auto shown = output;
            shownTexture = ldr;
#ifdef RME_HAS_MMD
            if (!effects.empty())
            {
                float delta = limit ? 1.f / 60 : std::min(.05f, dt);
                effectTime += delta;
                for (auto &effect : effects)
                {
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
#ifdef RME_HAS_MMD
            if (mmdRenderer)
                mmdRenderer->submitted(ticket);
#endif
#ifdef RME_HAS_LIVE2D
            if (liveRenderer)
                liveRenderer->submitted(ticket);
#endif
            if (++frame == limit)
                break;
        }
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
        mmdModel.reset();
#endif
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
