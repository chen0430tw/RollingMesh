#define NOMINMAX
#include "rme/math/Camera.hpp"
#include "rme/particles/Sparks.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <windows.h>
using namespace rme;
using namespace rme::rhi;
using namespace rme::particles;
void check(bool v, const char *s)
{
    if (!v)
        throw std::runtime_error(s);
    std::cout << "PASS " << s << std::endl;
}
int main(int argc, char **argv)
{
    HWND window = nullptr;
    try
    {
        auto backend = argc > 1 && std::string(argv[1]) == "d3d12" ? Backend::D3D12 : Backend::Vulkan;
        WNDCLASSW wc{};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"RME_sparks_test";
        RegisterClassW(&wc);
        window = CreateWindowW(wc.lpszClassName, L"Sparks test", WS_POPUP, 0, 0, 320, 240, nullptr, nullptr,
                               wc.hInstance, nullptr);
        auto d = backend == Backend::Vulkan ? createVulkanDevice({window, 320, 240, true, false})
                                            : createD3D12Device({window, 320, 240, true, false});
        Config cfg;
        cfg.capacity = 1024;
        cfg.rate = 0;
        cfg.burst = cfg.smoke = false;
        cfg.origin = {0, .05f, 0};
        AABB box{{.4f, 0, -.2f}, {.5f, 2, .2f}};
        Collider collider{{.4f, 0, -.2f, 0}, {.5f, 2, .2f, 0}};
        auto commands = d->createCommands();
        auto advance = [&](Sparks &s, float dt) {
            commands->reset();
            s.prepare(*commands, dt);
            commands->close();
            auto ticket = d->graphicsQueue().submit(*commands);
            d->graphicsQueue().fence().wait(ticket);
        };
        {
            Sparks physics(*d, cfg, RME_RHI_SHADER_DIR, Format::RGBA8, std::span(&box, 1));
            std::vector<Particle> initial(4);
            initial[0] = {{0, 1, 0, 0}, {1, -2, 0, 5}, {.02f, 0, 0, 0}};
            initial[1] = {{-.5f, .02f, 0, 0}, {0, -5, 0, 5}, {.02f, 0, 0, 0}};
            initial[2] = {{0, 1, 0, 0}, {100, 0, 0, 5}, {.02f, 0, 0, 0}};
            initial[3] = {{-.5f, .02f, 0, 0}, {0, .5f, 0, 5}, {.02f, 2, 0, 0}};
            physics.reset(initial);
            auto expected = initial;
            for (int step = 0; step < 8; ++step)
                for (auto &p : expected)
                    referenceStep(p, cfg, std::span(&collider, 1));
            advance(physics, 8.f / 120);
            auto actual = physics.readback();
            float error = 0;
            for (size_t i = 0; i < initial.size(); ++i)
                for (int k = 0; k < 4; ++k)
                {
                    error = std::max(error, std::abs(actual[i].positionAge[k] - expected[i].positionAge[k]));
                    error = std::max(error, std::abs(actual[i].velocityLife[k] - expected[i].velocityLife[k]));
                }
            std::cout << "CPU/GPU maximum physics error=" << error << std::endl;
            check(error < .0001f, "GPU gravity, drag, lifetime, plane/AABB collision match CPU reference");
            check(actual[1].positionAge[1] > .002f && actual[1].velocityLife[1] > 0,
                  "floor impact bounces and separates");
            check(actual[2].velocityLife[0] < 0 && actual[2].positionAge[0] < .4f,
                  "swept collision prevents high-speed AABB tunneling");
        }
        cfg.rate = 900;
        cfg.burst = cfg.smoke = true;
        Sparks fine(*d, cfg, RME_RHI_SHADER_DIR, Format::RGBA8), coarse(*d, cfg, RME_RHI_SHADER_DIR, Format::RGBA8);
        advance(fine, 1.f / 60);
        auto first = fine.readback();
        unsigned burstCount = 0;
        for (auto &p : first)
            if (p.shape[1] == 1 && p.velocityLife[3] > p.positionAge[3])
                ++burstCount;
        check(burstCount == 64, "center spark burst emitter initializes its bounded population");
        for (int frame = 1; frame < 30; ++frame)
            advance(fine, 1.f / 60);
        for (int frame = 0; frame < 15; ++frame)
            advance(coarse, 1.f / 30);
        auto a = fine.readback(), b = coarse.readback();
        check(fine.ticks() == 60 && coarse.ticks() == 60, "fixed 120 Hz simulation independent of render rate");
        check(std::memcmp(a.data(), b.data(), a.size() * sizeof(Particle)) == 0,
              "same seed and simulated duration produce identical GPU particles at 30/60 FPS");
        unsigned active = 0, smoke = 0;
        bool finite = true;
        for (auto &p : a)
            if (p.velocityLife[3] > p.positionAge[3])
            {
                ++active;
                if (p.shape[1] > 1.5f)
                    ++smoke;
                for (float v : p.positionAge)
                    finite &= std::isfinite(v);
            }
        check(finite, "finite particle states");
        check(active > 100 && smoke > 0, "fountain and smoke emitters produce live particles");
        auto color = d->createTexture(
            {320, 240, 1, 1, Format::RGBA8, TextureUsage::Color | TextureUsage::CopySource, "particle color"});
        auto depth = d->createTexture({320, 240, 1, 1, Format::Depth32, TextureUsage::Depth, "particle depth"});
        Camera camera({0, 1.2f, 3.5f}, {0, 1, 0}, {0, 1, 0}, .8f, 320.f / 240, .02f, 100);
        float vp[16];
        camera.viewProj(vp);
        auto render = [&](float clearDepth) {
            commands->reset();
            fine.prepare(*commands, 0);
            FrameGraph g;
            auto c = g.importTexture("color", color), z = g.importTexture("depth", depth);
            g.addPass("clear", {FrameGraph::write(c), FrameGraph::write(z, ResourceState::DepthWrite)},
                      [&](CommandList &base) {
                          auto &cmd = static_cast<GraphicsCommandList &>(base);
                          Rendering r;
                          r.colors = {{color, {0, 0, 0, 1}, true}};
                          r.depth = depth;
                          r.clearDepth = clearDepth;
                          cmd.beginRendering(r);
                          cmd.endRendering();
                      });
            fine.addPasses(g, c, color, z, depth, vp, {0, 1.2f, 3.5f}, {0, 1, 0});
            g.exportTexture(c, ResourceState::CopySource);
            std::string error;
            check(g.compile(error), "particle graph compiles");
            g.execute(*commands);
            commands->close();
            auto ticket = d->graphicsQueue().submit(*commands);
            d->graphicsQueue().fence().wait(ticket);
            return d->readTexture(color);
        };
        auto visible = render(1);
        size_t pixels = 0;
        for (size_t i = 0; i < visible.size(); i += 4)
            if (visible[i] || visible[i + 1] || visible[i + 2])
                ++pixels;
        check(pixels > 30, "instanced sparks/smoke render actual pixels");
        auto hidden = render(0);
        bool black = true;
        for (size_t i = 0; i < hidden.size(); i += 4)
            black &= hidden[i] == 0 && hidden[i + 1] == 0 && hidden[i + 2] == 0;
        check(black, "existing scene depth occludes particles");
        d->destroy(color);
        d->destroy(depth);
        Options options;
        check(options.parse("--sparks") && options.enabled && options.parse("--sparks=0") && !options.enabled,
              "particle CLI enable/disable");
        bool rejected = false;
        try
        {
            options.parse("--sparks-gravity=nan");
        }
        catch (...)
        {
            rejected = true;
        }
        check(rejected, "nonfinite particle parameters rejected");
        check(d->validationErrors() == 0, "native backend validation has no errors");
        DestroyWindow(window);
        return 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << std::endl;
        if (window)
            DestroyWindow(window);
        return 1;
    }
}
