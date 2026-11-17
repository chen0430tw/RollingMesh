#include "rme/platform/PreviewWindow.hpp"
#include "rme/physics/ElasticSurface.hpp"
#define NOMINMAX
#ifdef RME_HAS_PARTICLES
#include "rme/particles/Sparks.hpp"
#endif
#ifdef RME_HAS_MONO
#include "rme/script/ScriptEditor.hpp"
#endif
#include "rme/math/Camera.hpp"
#include "rme/mmd/MmdEffect.hpp"
#include "rme/mmd/MmdRenderer.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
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
int wmain(int argc, wchar_t **argv)
{
    try
    {
        Backend backend = Backend::Vulkan;
        auto previewOptions=rme::preview::Options::character();
        rme::physics::tmamts::ElasticOptions elasticOptions;
#ifdef RME_HAS_PARTICLES
        rme::particles::Options sparksOptions;
#endif
        bool validation = false, hidden = false, physics = true, ik = true, outlines = true, customModel = false,
             customVmd = false, hideOffscreen = false;
        uint32_t frames = 0;
        int morph = -1;
        std::string root = RME_MMD_ASSET_DIR, model = root + "/Gene_light.pmx", motion = root + "/motion/01_happy.vmd",
                    pose, capture, materialFx;
        std::vector<std::string> mmeFiles, postParameters, materialParameters, controlValues;
        std::string controller, controllerMotion, scriptAssembly, scriptSource;
        bool showScriptEditor = false;
        for (int i = 1; i < argc; ++i)
        {
            int length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, argv[i], -1, nullptr, 0, nullptr, nullptr);
            if (!length)
                throw std::runtime_error("invalid Unicode command line");
            std::string a(size_t(length), 0);
            WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, argv[i], -1, a.data(), length, nullptr, nullptr);
            a.pop_back();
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
            else if (a.rfind("--script-source=", 0) == 0)
                scriptSource = a.substr(16);
            else if (a.rfind("--script=", 0) == 0)
                scriptAssembly = a.substr(9);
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
            else if (a.rfind("--controller-vmd=", 0) == 0)
                controllerMotion = a.substr(17);
            else if (a.rfind("--controller=", 0) == 0)
                controller = a.substr(13);
            else if (a.rfind("--control=", 0) == 0)
                controlValues.push_back(a.substr(10));
            else if (a == "--hide-offscreen")
                hideOffscreen = true;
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
        previewOptions.validate();
        if (!hidden && !previewOptions.only)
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
#ifdef RME_HAS_MONO
        auto scriptEditor = std::make_unique<rme::script::ScriptEditor>(hwnd, &character, showScriptEditor && !hidden);
        if (!scriptSource.empty())
            scriptEditor->open(scriptSource);
        if (!scriptAssembly.empty())
            scriptEditor->loadAssembly(scriptAssembly);
#else
        if (!scriptAssembly.empty() || showScriptEditor || !scriptSource.empty())
            throw std::runtime_error("this build has no Mono SDK");
#endif
        if(elasticOptions.enabled) character.enableElastic(elasticOptions.config,elasticOptions.material);
        auto names = character.morphNames();
        auto controls = std::make_shared<rme::mmd::ControlObjects>();
        auto objectName = std::filesystem::u8path(model).filename().string();
        controls->bindModel(objectName, character);
        std::unique_ptr<rme::mmd::Model> controllerModel;
        if (!controller.empty())
        {
            controllerModel = std::make_unique<rme::mmd::Model>(controller);
            controls->bindModel(std::filesystem::u8path(controller).filename().string(), *controllerModel);
            if (!controllerMotion.empty())
                controllerModel->loadMotion(controllerMotion);
        }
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

#ifdef RME_HAS_PARTICLES
        std::unique_ptr<rme::particles::Sparks> sparks;
        if (sparksOptions.enabled)
            sparks =
                std::make_unique<rme::particles::Sparks>(*d, sparksOptions.config, RME_RHI_SHADER_DIR, Format::RGBA8);
        if (sparks && sparksOptions.config.meshCollision)
            sparks->setCollisionMesh(character.vertices(), character.indices());
#endif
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
            for (auto &effect : effects)
                effect->setControlObjects(controls);
            std::unique_ptr<rme::mmd::Effect> objectEffect;
            if (!materialFx.empty())
            {
                objectEffect = std::make_unique<rme::mmd::Effect>(*d, materialFx);
                objectEffect->setControlObjects(controls, objectName);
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
            rme::preview::OrbitCamera orbit(previewOptions.camera);
            auto preview=std::make_unique<rme::preview::Window>(*d,hwnd,orbit,previewOptions,RME_RHI_SHADER_DIR,hidden);
            auto previous = std::chrono::steady_clock::now();
            while (!quit)
            {
                MSG message;
                while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
                {
                    if (message.message == WM_QUIT)
                        quit = true;
#ifdef RME_HAS_MONO
                    if (scriptEditor->message(&message))
                        continue;
#endif
                    if (message.hwnd == hwnd && message.message == WM_KEYDOWN && !(message.lParam & (1 << 30)))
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
                preview->updateKeys(dt);
#ifdef RME_HAS_MONO
                scriptEditor->update(paused ? 0.f : dt);
#endif
                if (!paused)
                {
                    character.advance(dt, physics, ik);
                    if (controllerModel)
                        controllerModel->advance(dt, false);
                }
                auto eye=orbit.eye();const auto& view=orbit.state();
                rme::Camera camera(eye,view.target,{0,1,0},view.fov,float(width)/height,.02f,1500);
                float vp[16];
                camera.viewProj(vp);
                auto frame = d->beginFrame();
                if (!frame)
                {
                    d->resize(width, height);
                    continue;
                }
                renderer.prepare(*frame.commands);
#ifdef RME_HAS_PARTICLES
                if (sparks)
                {
                    if (!paused)
                        sparks->updateCollisionMesh(character.vertices());
                    sparks->prepare(*frame.commands, paused ? 0.f : dt);
                }
#endif
                rme::FrameGraph graph;
                auto color = graph.importTexture("MMD color", target), z = graph.importTexture("MMD depth", depth),
                     swap = graph.importTexture("swapchain", frame.color);
                renderer.addPasses(graph, color, target, z, depth, vp, eye, true, outlines);
#ifdef RME_HAS_PARTICLES
                if (sparks)
                    sparks->addPasses(graph, color, target, z, depth, vp, eye, {0, .9f, 0});
#endif
                auto shown = color;
                captureTexture = target;
                if (!effects.empty())
                {
                    effectTime += dt;
                    for (auto &effect : effects)
                    {
                        rme::mmd::Effect::Object actor{objectName, &renderer, !hideOffscreen};
                        effect->setScene(std::span(&actor, 1), vp, eye);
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
                auto ticket = d->endFrame(frame);
                renderer.submitted(ticket);
#ifdef RME_HAS_PARTICLES
                if (sparks)
                    sparks->submitted(ticket);
#endif
                preview->present(captureTexture,width,height);
                if (++count == frames)
                    break;
            }
            if(previewOptions.report)preview->report();
            preview.reset();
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
        if(elasticOptions.report) if(auto s=character.elasticStatistics())
            std::cout << "[elastic-result] membrane_error="<<s->membraneError<<" curvature_error="<<s->curvatureError<<" penetration="<<s->penetration<<" contacts="<<s->contacts<<" capped="<<s->contactBudgetExceeded<<" ccd_limits="<<s->conservativeLimits<<" rest_filtered="<<s->restFiltered<<'\n';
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
        std::cout << "[MMD] validationErrors=" << errors << '\n';
        d->destroy(group);
        d->destroy(target);
        d->destroy(depth);
        d->destroy(composite);
#ifdef RME_HAS_MONO
        scriptEditor.reset();
#endif
        DestroyWindow(hwnd);
        return errors ? 1 : 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
