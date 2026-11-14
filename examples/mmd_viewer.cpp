#define NOMINMAX
#include "rme/math/Camera.hpp"
#include "rme/mmd/MmdEffect.hpp"
#include "rme/mmd/MmdRenderer.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <sstream>
#include <windows.h>
using namespace rme::rhi;
std::vector<uint8_t> shader(const char *stage, Backend b)
{
    std::ifstream f(std::string(RME_RHI_SHADER_DIR) + "/fullscreen." + stage + (b == Backend::Vulkan ? ".vk" : ".dx"),
                    std::ios::binary);
    if (!f)
        throw std::runtime_error("missing composite shader");
    return {std::istreambuf_iterator<char>(f), {}};
}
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
        bool validation = false, hidden = false, physics = true, ik = true, outlines = true, customModel = false,
             customVmd = false;
        uint32_t frames = 0;
        int morph = -1;
        std::string root = RME_MMD_ASSET_DIR, model = root + "/Gene_light.pmx", motion = root + "/motion/01_happy.vmd",
                    pose, capture, materialFx;
        std::vector<std::string> mmeFiles, postParameters, materialParameters;
        for (int i = 1; i < argc; ++i)
        {
            std::string a = argv[i];
            if (a == "--backend=d3d12")
                backend = Backend::D3D12;
            else if (a == "--validation")
                validation = true;
            else if (a == "--hidden")
                hidden = true;
            else if (a == "--physics=0")
                physics = false;
            else if (a == "--ik=0")
                ik = false;
            else if (a == "--outline=0")
                outlines = false;
            else if (a.rfind("--model=", 0) == 0)
            {
                model = a.substr(8);
                customModel = true;
            }
            else if (a.rfind("--vmd=", 0) == 0)
            {
                motion = a.substr(6);
                if (motion == "none")
                    motion.clear();
                customVmd = true;
            }
            else if (a.rfind("--pose=", 0) == 0)
                pose = a.substr(7);
            else if (a.rfind("--morph=", 0) == 0)
                morph = std::stoi(a.substr(8));
            else if (a.rfind("--frames=", 0) == 0)
                frames = std::stoul(a.substr(9));
            else if (a.rfind("--mme-param=", 0) == 0)
                postParameters.push_back(a.substr(12));
            else if (a.rfind("--material-param=", 0) == 0)
                materialParameters.push_back(a.substr(17));
            else if (a == "--mme")
                mmeFiles.push_back(std::string(RME_MME_EFFECT_DIR) + "/cinematic/effect.rmefx");
            else if (a == "--material-fx")
                materialFx = std::string(RME_MME_EFFECT_DIR) + "/rim_toon/effect.rmefx";
            else if (a.rfind("--material-fx=", 0) == 0)
                materialFx = a.substr(14);
            else if (a.rfind("--mme=", 0) == 0)
                mmeFiles.push_back(a.substr(6));
            else if (a.rfind("--capture=", 0) == 0)
                capture = a.substr(10);
            else if (a != "--backend=vulkan")
                throw std::invalid_argument("unknown argument: " + a);
        }
        if (customModel && !customVmd)
            motion.clear();
        SetProcessDPIAware();
        WNDCLASSW wc{};
        wc.lpfnWndProc = windowProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"RME_MMD";
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        RegisterClassW(&wc);
        RECT r{0, 0, 960, 720};
        AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
        auto hwnd =
            CreateWindowW(wc.lpszClassName, backend == Backend::Vulkan ? L"RME MMD — Vulkan" : L"RME MMD — D3D12",
                          WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top,
                          nullptr, nullptr, wc.hInstance, nullptr);
        if (!hwnd)
            throw std::runtime_error("cannot create MMD window");
        if (!hidden)
            ShowWindow(hwnd, SW_SHOW);
        auto d = backend == Backend::Vulkan ? createVulkanDevice({hwnd, 960, 720, validation, true})
                                            : createD3D12Device({hwnd, 960, 720, validation, true});
        rme::mmd::Model character(model);
        if (!motion.empty())
            character.loadMotion(motion);
        if (!pose.empty())
            character.loadPose(pose);
        if (morph >= 0)
            character.setMorph(uint32_t(morph), 1);
        std::cout << "[MMD asset credit] CG-CA Gene (c) 2023 by Nagoya Institute of Technology, Moonshot R&D Goal 1 "
                     "Avatar Symbiotic Society (default sample only)\n";
        auto names = character.morphNames();
        uint32_t width = 960, height = 720, count = 0;
        Texture target{}, depth{};
        BindingGroup group{};
        PipelineDesc p;
        p.vertex = shader("vs", backend);
        p.pixel = shader("ps", backend);
        p.colors = {d->backbufferFormat()};
        p.depthTest = p.depthWrite = false;
        p.bindings = {{0, BindingType::Texture}, {8, BindingType::Sampler, {Filter::Linear, Address::Clamp}}};
        auto composite = d->createPipeline(p);
        {
            rme::mmd::Renderer renderer(*d, character, RME_RHI_SHADER_DIR);
            std::vector<std::unique_ptr<rme::mmd::Effect>> effects;
            for (auto &file : mmeFiles)
                effects.push_back(std::make_unique<rme::mmd::Effect>(*d, file));
            std::unique_ptr<rme::mmd::Effect> objectEffect;
            if (!materialFx.empty())
            {
                objectEffect = std::make_unique<rme::mmd::Effect>(*d, materialFx);
                renderer.setEffect(objectEffect.get());
            }
            auto parameters = [](rme::mmd::Effect *effect, const std::vector<std::string> &items) {
                if (!effect && !items.empty())
                    throw std::invalid_argument("parameter override requires an effect");
                for (auto &item : items)
                {
                    auto colon = item.find(':');
                    if (colon == std::string::npos)
                        throw std::invalid_argument("parameter syntax: name:value[,value]");
                    std::istringstream values(item.substr(colon + 1));
                    std::string term;
                    std::vector<float> numbers;
                    while (std::getline(values, term, ','))
                    {
                        size_t used = 0;
                        float value = std::stof(term, &used);
                        if (used != term.size())
                            throw std::invalid_argument("invalid numeric parameter");
                        numbers.push_back(value);
                    }
                    effect->setParameter(item.substr(0, colon), numbers);
                }
            };
            parameters(effects.empty() ? nullptr : effects.back().get(), postParameters);
            parameters(objectEffect.get(), materialParameters);
            Texture captureTexture{}, sampledTexture{};
            float effectTime = 0;
            auto targets = [&](uint32_t w, uint32_t h) {
                if (target)
                {
                    d->graphicsQueue().waitIdle();
                    d->destroy(group);
                    d->destroy(target);
                    d->destroy(depth);
                }
                width = w;
                height = h;
                target = d->createTexture({w, h, 1, 1, Format::RGBA8,
                                           TextureUsage::Color | TextureUsage::Sampled | TextureUsage::CopySource,
                                           "MMD output"});
                depth = d->createTexture({w, h, 1, 1, Format::Depth32, TextureUsage::Depth, "MMD depth"});
                Binding b{0, target};
                group = d->createBindings(composite, std::span(&b, 1));
                sampledTexture = target;
            };
            targets(width, height);
            bool quit = false, paused = false;
            float yaw = 0, pitch = .08f, distance = 3.15f;
            auto previous = std::chrono::steady_clock::now();
            while (!quit)
            {
                MSG message;
                while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
                {
                    if (message.message == WM_QUIT)
                        quit = true;
                    if (message.message == WM_KEYDOWN && !(message.lParam & (1 << 30)))
                    {
                        switch (message.wParam)
                        {
                        case VK_SPACE:
                            paused = !paused;
                            std::cout << "[MMD] paused=" << paused << '\n';
                            break;
                        case 'P':
                            physics = !physics;
                            std::cout << "[MMD] physics=" << physics << '\n';
                            break;
                        case 'I':
                            ik = !ik;
                            std::cout << "[MMD] ik=" << ik << '\n';
                            break;
                        case 'O':
                            outlines = !outlines;
                            std::cout << "[MMD] outlines=" << outlines << '\n';
                            break;
                        case 'R':
                            character.reset();
                            std::cout << "[MMD] replay\n";
                            break;
                        case 'M':
                            if (!names.empty())
                            {
                                character.clearMorphs();
                                morph = (morph + 1) % int(names.size());
                                character.setMorph(morph, 1);
                                std::cout << "[MMD] morph=" << morph << ' ' << names[morph] << '\n';
                            }
                            break;
                        }
                    }
                    TranslateMessage(&message);
                    DispatchMessageW(&message);
                }
                if (quit || GetForegroundWindow() == hwnd && (GetAsyncKeyState(VK_ESCAPE) & 0x8000))
                    break;
                RECT area;
                GetClientRect(hwnd, &area);
                if (!area.right || !area.bottom)
                {
                    Sleep(10);
                    continue;
                }
                if (width != uint32_t(area.right) || height != uint32_t(area.bottom))
                {
                    d->resize(area.right, area.bottom);
                    targets(area.right, area.bottom);
                }
                auto now = std::chrono::steady_clock::now();
                float dt = frames ? 1.f / 60 : std::min(.05f, std::chrono::duration<float>(now - previous).count());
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
                        pitch = std::max(pitch - dt, -.4f);
                    if (GetAsyncKeyState('W') & 0x8000)
                        distance = std::max(1.f, distance - dt * 2);
                    if (GetAsyncKeyState('S') & 0x8000)
                        distance = std::min(15.f, distance + dt * 2);
                }
                if (!paused)
                    character.advance(dt, physics, ik);
                rme::Vec3 eye{std::sin(yaw) * distance * std::cos(pitch), .9f + std::sin(pitch) * distance,
                              std::cos(yaw) * distance * std::cos(pitch)};
                rme::Camera camera(eye, {0, .9f, 0}, {0, 1, 0}, .78539816f, float(width) / height, .02f, 100);
                float vp[16];
                camera.viewProj(vp);
                auto frame = d->beginFrame();
                if (!frame)
                {
                    d->resize(width, height);
                    continue;
                }
                renderer.prepare(*frame.commands);
                rme::FrameGraph graph;
                auto color = graph.importTexture("MMD color", target), z = graph.importTexture("MMD depth", depth),
                     swap = graph.importTexture("swapchain", frame.color);
                renderer.addPasses(graph, color, target, z, depth, vp, eye, true, outlines);
                auto shown = color;
                captureTexture = target;
                if (!effects.empty())
                {
                    effectTime += dt;
                    for (auto &effect : effects)
                    {
                        auto result = effect->addPasses(graph, shown, captureTexture, width, height, effectTime, dt);
                        shown = result.resource;
                        captureTexture = result.texture;
                    }
                    if (sampledTexture != captureTexture)
                    {
                        d->destroy(group);
                        Binding binding{0, captureTexture};
                        group = d->createBindings(composite, std::span(&binding, 1));
                        sampledTexture = captureTexture;
                    }
                }
                graph.addPass("MMD composite", {rme::FrameGraph::read(shown), rme::FrameGraph::write(swap)},
                              [&](CommandList &base) {
                                  auto &c = static_cast<GraphicsCommandList &>(base);
                                  Rendering render;
                                  render.colors = {{frame.color}};
                                  c.beginRendering(render);
                                  c.setPipeline(composite);
                                  c.setBindings(group);
                                  c.draw(3);
                                  c.endRendering();
                              });
                graph.exportTexture(swap, ResourceState::Present);
                std::string error;
                if (!graph.compile(error))
                    throw std::runtime_error(error);
                graph.execute(*frame.commands);
                renderer.submitted(d->endFrame(frame));
                if (++count == frames)
                    break;
            }
            if (!capture.empty())
            {
                auto rgba = d->readTexture(captureTexture);
                std::ofstream f(capture, std::ios::binary);
                if (!f)
                    throw std::runtime_error("cannot write MMD capture");
                f << "P6\n" << width << ' ' << height << "\n255\n";
                for (size_t i = 0; i < rgba.size(); i += 4)
                    f.write(reinterpret_cast<char *>(rgba.data() + i), 3);
            }
            std::cout << "[MMD] backend=" << (backend == Backend::Vulkan ? "Vulkan" : "D3D12") << " frames=" << count
                      << " physics=" << physics << " ik=" << ik << '\n';
        }
        d->graphicsQueue().waitIdle();
        auto errors = d->validationErrors();
        std::cout << "[MMD] validationErrors=" << errors << '\n';
        d->destroy(group);
        d->destroy(target);
        d->destroy(depth);
        d->destroy(composite);
        DestroyWindow(hwnd);
        return errors ? 1 : 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
