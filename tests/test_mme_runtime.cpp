#include "rme/mmd/MmdEffect.hpp"
#include <cmath>
#include <iostream>
#include <limits>
using namespace rme;
using namespace rme::rhi;
void check(bool ok, const char *message)
{
    if (!ok)
        throw std::runtime_error(message);
}
int main(int argc, char **argv)
{
    try
    {
        bool vulkan = argc < 2 || std::string(argv[1]) != "d3d12";
        DeviceDesc desc;
        desc.validation = true;
        desc.vsync = false;
        auto d = vulkan ? createVulkanDevice(desc) : createD3D12Device(desc);
        std::vector<Texture> inputs;
        {
            mmd::Effect fx(*d, std::string(RME_MME_EFFECT_DIR) + "/invert/effect.rmefx");
            for (auto size : {std::pair{16u, 16u}, std::pair{27u, 11u}})
            {
                auto [w, h] = size;
                std::vector<uint8_t> expected(size_t(w) * h * 4);
                for (uint32_t y = 0; y < h; ++y)
                    for (uint32_t x = 0; x < w; ++x)
                    {
                        auto i = (size_t(y) * w + x) * 4;
                        expected[i] = (x * 13 + y * 7) % 256;
                        expected[i + 1] = (x * 5 + y * 11) % 256;
                        expected[i + 2] = (x * 3 + y * 17) % 256;
                        expected[i + 3] = 255;
                    }
                auto source = d->createTexture(
                    {w, h, 1, 1, Format::RGBA8, TextureUsage::Sampled, "MME reference input"}, bytes(expected));
                inputs.push_back(source);
                FrameGraph graph;
                auto input = graph.importTexture("input", source, true);
                auto output = fx.addPasses(graph, input, source, w, h, 1, 1.f / 60);
                graph.exportTexture(output.resource, ResourceState::ShaderRead);
                std::string error;
                check(graph.compile(error), error.c_str());
                auto commands = d->createCommands();
                commands->reset();
                graph.execute(*commands);
                commands->close();
                auto fence = d->graphicsQueue().submit(*commands);
                d->graphicsQueue().fence().wait(fence);
                auto actual = d->readTexture(output.texture);
                check(actual.size() == expected.size(), "wrong output dimensions");
                int maximum = 0;
                for (size_t i = 0; i < actual.size(); ++i)
                    maximum = std::max(maximum, std::abs(int(actual[i]) - (i % 4 == 3 ? 255 : 255 - int(expected[i]))));
                check(maximum <= 1, "GPU result differs from CPU inverse-color reference");
            }
        }
        {
            mmd::Effect fx(*d, std::string(RME_MME_EFFECT_DIR) + "/cinematic/effect.rmefx");
            std::array<float, 1> value{.75f};
            fx.setParameter("Exposure", value);
            bool rejected = false;
            try
            {
                fx.setParameter("Missing", value);
            }
            catch (const std::exception &)
            {
                rejected = true;
            }
            check(rejected, "unknown parameter accepted");
            rejected = false;
            value[0] = std::numeric_limits<float>::quiet_NaN();
            try
            {
                fx.setParameter("Exposure", value);
            }
            catch (const std::exception &)
            {
                rejected = true;
            }
            check(rejected, "nonfinite parameter accepted");
            rejected = false;
            std::array<float, 2> wide{};
            try
            {
                fx.setParameter("Exposure", wide);
            }
            catch (const std::exception &)
            {
                rejected = true;
            }
            check(rejected, "incorrect parameter width accepted");
        }
        {
            std::vector<uint8_t> checker(128 * 128 * 4, 255);
            for (int y = 0; y < 128; ++y)
                for (int x = 0; x < 128; ++x)
                {
                    auto i = (y * 128 + x) * 4;
                    checker[i] = checker[i + 1] = checker[i + 2] = ((x + y) & 1) ? 255 : 0;
                }
            auto source = d->createTexture({128, 128, 8, 1, Format::RGBA8, TextureUsage::Sampled, "MME mip fixture"},
                                           bytes(checker));
            inputs.push_back(source);
            int values[2]{};
            int k = 0;
            for (auto name : {"sample_point", "sample_mips"})
            {
                mmd::Effect fx(*d, std::string(RME_MME_EFFECT_DIR) + "/" + name + "/effect.rmefx");
                FrameGraph graph;
                auto input = graph.importTexture("checker", source, true);
                auto output = fx.addPasses(graph, input, source, 1, 1, 0, 1.f / 60);
                graph.exportTexture(output.resource, ResourceState::ShaderRead);
                std::string error;
                check(graph.compile(error), error.c_str());
                auto commands = d->createCommands();
                commands->reset();
                graph.execute(*commands);
                commands->close();
                auto fence = d->graphicsQueue().submit(*commands);
                d->graphicsQueue().fence().wait(fence);
                auto pixels = d->readTexture(output.texture);
                values[k++] = pixels[0];
            }
            check(values[0] >= 254 && values[1] >= 126 && values[1] <= 129,
                  "MME point/mip sampler states differ from expected checkerboard values");
        }
        for (auto t : inputs)
            d->destroy(t);
        d->graphicsQueue().waitIdle();
        check(d->validationErrors() == 0, "native validation errors");
        std::cout << "MME CPU-reference inversion, resize, parameters, point/mip samplers, native validation: PASS\n";
        return 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
