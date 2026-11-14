#define NOMINMAX
#include "rme/live2d/Live2DRenderer.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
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
        bool validation = false, hidden = false, physics = true;
        uint32_t frames = 0, motion = 0;
        int expression = -1;
        std::string capture, model = std::string(RME_CUBISM_RESOURCE_DIR) + "/Haru/Haru.model3.json";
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
            else if (a.rfind("--frames=", 0) == 0)
                frames = std::stoul(a.substr(9));
            else if (a.rfind("--capture=", 0) == 0)
                capture = a.substr(10);
            else if (a.rfind("--model=", 0) == 0)
                model = a.substr(8);
            else if (a.rfind("--motion=", 0) == 0)
                motion = std::stoul(a.substr(9));
            else if (a.rfind("--expression=", 0) == 0)
                expression = std::stoi(a.substr(13));
            else if (a != "--backend=vulkan")
                throw std::invalid_argument("unknown argument: " + a);
        }
        SetProcessDPIAware();
        WNDCLASSW wc{};
        wc.lpfnWndProc = windowProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"RME_Live2D";
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        RegisterClassW(&wc);
        RECT rect{0, 0, 960, 720};
        AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);
        auto hwnd =
            CreateWindowW(wc.lpszClassName, backend == Backend::Vulkan ? L"RME Live2D — Vulkan" : L"RME Live2D — D3D12",
                          WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left,
                          rect.bottom - rect.top, nullptr, nullptr, wc.hInstance, nullptr);
        if (!hwnd)
            throw std::runtime_error("cannot create Live2D window");
        if (!hidden)
            ShowWindow(hwnd, SW_SHOW);
        auto d = backend == Backend::Vulkan ? createVulkanDevice({hwnd, 960, 720, validation, true})
                                            : createD3D12Device({hwnd, 960, 720, validation, true});
        rme::live2d::Model character(model);
        if (character.motionCount())
            character.motion(motion);
        else if (motion)
            throw std::out_of_range("model has no motions");
        if (expression >= 0)
            character.expression(expression);
        uint32_t width = 960, height = 720, count = 0;
        Texture target{};
        BindingGroup group{};
        PipelineDesc pd;
        pd.vertex = shader("vs", backend);
        pd.pixel = shader("ps", backend);
        pd.colors = {d->backbufferFormat()};
        pd.depthTest = pd.depthWrite = false;
        pd.bindings = {{0, BindingType::Texture}, {8, BindingType::Sampler, {Filter::Linear, Address::Clamp}}};
        auto composite = d->createPipeline(pd);
        {
            rme::live2d::Renderer renderer(*d, character, RME_RHI_SHADER_DIR);
            auto targets = [&](uint32_t w, uint32_t h) {
                if (target)
                {
                    d->graphicsQueue().waitIdle();
                    d->destroy(group);
                    d->destroy(target);
                }
                width = w;
                height = h;
                target = d->createTexture({w, h, 1, 1, Format::RGBA8,
                                           TextureUsage::Color | TextureUsage::Sampled | TextureUsage::CopySource,
                                           "Live2D output"});
                Binding b{0, target};
                group = d->createBindings(composite, std::span(&b, 1));
            };
            targets(width, height);
            bool quit = false;
            float time = 0;
            auto last = std::chrono::steady_clock::now();
            while (!quit)
            {
                MSG msg;
                while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
                {
                    if (msg.message == WM_QUIT)
                        quit = true;
                    if (msg.message == WM_KEYDOWN && !(msg.lParam & (1 << 30)))
                    {
                        if (msg.wParam == 'M' && character.motionCount())
                        {
                            character.motion(motion = (motion + 1) % character.motionCount());
                            std::cout << "[Live2D] motion=" << motion << '\n';
                        }
                        if (msg.wParam == 'E' && character.expressionCount())
                        {
                            character.expression(
                                uint32_t(expression = (expression + 1) % int(character.expressionCount())));
                            std::cout << "[Live2D] expression=" << expression << '\n';
                        }
                        if (msg.wParam == 'P')
                        {
                            physics = !physics;
                            std::cout << "[Live2D] physics=" << physics << '\n';
                        }
                    }
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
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
                float dt = frames ? 1.f / 60 : std::min(.05f, std::chrono::duration<float>(now - last).count());
                last = now;
                time += dt;
                float x = .25f * std::sin(time * 1.7f), y = .12f * std::sin(time * .9f);
                if (GetForegroundWindow() == hwnd && (GetAsyncKeyState(VK_LBUTTON) & 0x8000))
                {
                    POINT p;
                    GetCursorPos(&p);
                    ScreenToClient(hwnd, &p);
                    x = std::clamp(float(p.x) / width * 2 - 1, -1.f, 1.f);
                    y = std::clamp(1 - float(p.y) / height * 2, -1.f, 1.f);
                }
                character.update(dt, x, y, physics);
                auto frame = d->beginFrame();
                if (!frame)
                {
                    d->resize(width, height);
                    continue;
                }
                renderer.prepare(*frame.commands);
                rme::FrameGraph graph;
                auto image = graph.importTexture("Live2D output", target),
                     swap = graph.importTexture("swapchain", frame.color);
                renderer.addPasses(graph, image, target, width, height);
                graph.addPass("Live2D composite", {rme::FrameGraph::read(image), rme::FrameGraph::write(swap)},
                              [&](CommandList &base) {
                                  auto &c = static_cast<GraphicsCommandList &>(base);
                                  Rendering r;
                                  r.colors = {{frame.color}};
                                  c.beginRendering(r);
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
                auto rgba = d->readTexture(target);
                std::ofstream f(capture, std::ios::binary);
                if (!f)
                    throw std::runtime_error("cannot open Live2D capture");
                f << "P6\n" << width << ' ' << height << "\n255\n";
                for (size_t i = 0; i < rgba.size(); i += 4)
                    f.write(reinterpret_cast<char *>(rgba.data() + i), 3);
            }
            std::cout << "[Live2D] backend=" << (backend == Backend::Vulkan ? "Vulkan" : "D3D12") << " frames=" << count
                      << " masks=" << renderer.maskCount() << " physics=" << physics << "\n";
        }
        d->graphicsQueue().waitIdle();
        auto errors = d->validationErrors();
        std::cout << "[Live2D] validationErrors=" << errors << '\n';
        d->destroy(group);
        d->destroy(target);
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
