#define NOMINMAX
#include "rme/rhi/RenderDevice.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <windows.h>
using namespace rme::rhi;
void check(bool v, const char *s)
{
    if (!v)
        throw std::runtime_error(s);
    std::cout << "PASS " << s << std::endl;
}
std::vector<uint8_t> shader(const char *stage, Backend b)
{
    std::ifstream f(std::string(RME_RHI_SHADER_DIR) + "/fullscreen." + stage + (b == Backend::Vulkan ? ".vk" : ".dx"),
                    std::ios::binary);
    if (!f)
        throw std::runtime_error("shader missing");
    return {std::istreambuf_iterator<char>(f), {}};
}
int main(int argc, char **argv)
{
    HWND a = nullptr, b = nullptr;
    try
    {
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"RME_PresentationTest";
        RegisterClassW(&wc);
        a = CreateWindowW(wc.lpszClassName, L"main", WS_POPUP, 0, 0, 128, 128, nullptr, nullptr, wc.hInstance, nullptr);
        b = CreateWindowW(wc.lpszClassName, L"preview", WS_POPUP, 0, 0, 128, 128, nullptr, nullptr, wc.hInstance,
                          nullptr);
        auto backend = argc > 1 && std::string(argv[1]) == "d3d12" ? Backend::D3D12 : Backend::Vulkan;
        auto d = backend == Backend::Vulkan ? createVulkanDevice({a, 128, 128, true, false})
                                            : createD3D12Device({a, 128, 128, true, false});
        auto extra = d->createPresentation({b, 128, 128, true, false});
        check(extra->backbufferFormat() == d->backbufferFormat(), "compatible preview format");
        std::vector<uint8_t> pixels(16, 255);
        auto source =
            d->createTexture({2, 2, 1, 1, Format::RGBA8, TextureUsage::Sampled, "shared source"}, bytes(pixels));
        PipelineDesc pd;
        pd.vertex = shader("vs", backend);
        pd.pixel = shader("ps", backend);
        pd.colors = {d->backbufferFormat()};
        pd.depthTest = pd.depthWrite = false;
        pd.bindings = {{0, BindingType::Texture}, {8, BindingType::Sampler}};
        auto pipe = d->createPipeline(pd);
        Binding binding{0, source};
        auto group = d->createBindings(pipe, std::span(&binding, 1));
        auto draw = [&](Frame &f) {
            check(bool(f), "acquired swapchain frame");
            auto &c = *f.commands;
            c.transition(source, ResourceState::ShaderRead);
            c.transition(f.color, ResourceState::ColorWrite);
            Rendering out;
            out.colors = {{f.color}};
            c.beginRendering(out);
            c.setPipeline(pipe);
            c.setBindings(group);
            c.draw(3);
            c.endRendering();
        };
        for (int i = 0; i < 12; ++i)
        {
            auto main = d->beginFrame();
            draw(main);
            if (i == 0)
            {
                bool rejected = false;
                try
                {
                    auto bad = d->createPresentation({b, 128, 128});
                }
                catch (const std::logic_error &)
                {
                    rejected = true;
                }
                check(rejected, "active main frame rejects surface context switching");
            }
            d->endFrame(main);
            auto f = extra->beginFrame();
            draw(f);
            extra->endFrame(f);
            if (i == 4)
            {
                SetWindowPos(b, nullptr, 0, 0, 192, 160, SWP_NOZORDER | SWP_NOACTIVATE);
                extra->resize(192, 160);
            }
            if (i == 7)
            {
                SetWindowPos(a, nullptr, 0, 0, 160, 144, SWP_NOZORDER | SWP_NOACTIVATE);
                d->resize(160, 144);
            }
        }
        extra.reset();
        extra = d->createPresentation({b, 192, 160, true, false});
        auto f = extra->beginFrame();
        draw(f);
        extra->endFrame(f);
        extra.reset();
        d->graphicsQueue().waitIdle();
        d->destroy(group);
        d->destroy(pipe);
        d->destroy(source);
        check(d->validationErrors() == 0,
              "shared-device dual swapchains resize/reopen without native validation errors");
        d.reset();
        DestroyWindow(b);
        DestroyWindow(a);
        return 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << std::endl;
        if (b)
            DestroyWindow(b);
        if (a)
            DestroyWindow(a);
        return 1;
    }
}
