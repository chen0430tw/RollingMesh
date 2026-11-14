#define NOMINMAX
#include "rme/render/FrameGraph.hpp"
#include "rme/rhi/RenderDevice.hpp"
#include "rme/rhi/UploadRing.hpp"
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <windows.h>
using namespace rme::rhi;
void require(bool ok, const char *message)
{
    if (!ok)
        throw std::runtime_error(message);
}
std::vector<uint8_t> shader(const char *name, const char *stage, Backend backend)
{
    std::ifstream f(std::string(RME_RHI_SHADER_DIR) + "/" + name + "." + stage +
                        (backend == Backend::Vulkan ? ".vk" : ".dx"),
                    std::ios::binary);
    if (!f)
        throw std::runtime_error("missing shader");
    return {std::istreambuf_iterator<char>(f), {}};
}
struct PC
{
    float mvp[16]{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float tint[4]{1, 1, 1, 1}, eye[4]{0, 0, 5, 0}, mat[4]{0, 0, 0, 1};
};
struct Vertex
{
    float pos[3], normal[3], color[4], uv[2];
};
LRESULT CALLBACK windowProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    return DefWindowProcW(h, m, w, l);
}
void extensions(RenderDevice &d)
{
    auto destination =
        d.createBuffer({128, BufferUsage::CopyDestination | BufferUsage::CopySource, Memory::DeviceLocal, "ring test"});
    {
        UploadRing ring(d, 512);
        std::vector<uint32_t> expected(32);
        for (uint32_t frame = 0; frame < 24; ++frame)
        {
            for (uint32_t i = 0; i < 32; ++i)
                expected[i] = frame * 100 + i;
            ring.begin();
            auto allocation = ring.upload(bytes(expected));
            auto c = d.createCommands();
            c->transition(allocation.buffer, BufferState::CopySource);
            c->transition(destination, BufferState::CopyDestination);
            c->copyBuffer(allocation.buffer, destination, 128, allocation.offset);
            c->close();
            ring.submitted(d.graphicsQueue().submit(*c));
        }
        auto actual = d.readBuffer(destination, 128);
        require(std::memcmp(actual.data(), expected.data(), 128) == 0, "upload ring reuse corrupted data");
    }
    d.destroy(destination);
    auto target =
        d.createTexture({16, 16, 1, 1, Format::RGBA8, TextureUsage::Color | TextureUsage::CopySource, "blend fixture"});
    for (int mode = 0; mode < 4; ++mode)
    {
        PipelineDesc pd;
        pd.vertex = shader("blend", "vs", d.backend());
        pd.pixel = shader("blend", "ps", d.backend());
        pd.constants = 16;
        pd.colors = {Format::RGBA8};
        pd.depthTest = pd.depthWrite = false;
        pd.blend = true;
        pd.blending.sourceColor = mode == 2   ? BlendFactor::DestinationColor
                                  : mode == 3 ? BlendFactor::Zero
                                              : BlendFactor::One;
        pd.blending.destinationColor = mode == 1   ? BlendFactor::One
                                       : mode == 3 ? BlendFactor::InverseSourceColor
                                                   : BlendFactor::InverseSourceAlpha;
        pd.blending.sourceAlpha = mode == 0 ? BlendFactor::One : BlendFactor::Zero;
        pd.blending.destinationAlpha = mode == 0 || mode == 3 ? BlendFactor::InverseSourceAlpha : BlendFactor::One;
        auto p = d.createPipeline(pd);
        auto c = d.createCommands();
        c->transition(target, ResourceState::ColorWrite);
        Rendering r;
        r.colors = {{target, {.2f, .4f, .6f, .8f}}};
        if (mode == 3)
            for (float &x : r.colors[0].clear)
                x = 1;
        c->beginRendering(r);
        c->setPipeline(p);
        std::array<float, 4> color{.3f, .1f, .05f, .5f};
        if (mode == 3)
            color = {.25f, .25f, .25f, .25f};
        c->setConstants(bytes(color));
        c->draw(3);
        c->endRendering();
        c->close();
        d.graphicsQueue().submit(*c);
        auto image = d.readTexture(target);
        float expected[4][4] = {
            {.4f, .3f, .35f, .9f}, {.5f, .5f, .65f, .8f}, {.16f, .24f, .33f, .8f}, {.75f, .75f, .75f, .75f}};
        for (int k = 0; k < 4; ++k)
            require(std::abs(image[(8 * 16 + 8) * 4 + k] / 255.f - expected[mode][k]) < .01,
                    "blend-factor fixture mismatch");
        d.destroy(p);
    }
    // Exercise the actual Live2D shader, including inverse clipping and premultiplication.
    struct V
    {
        float x, y, u, v;
    };
    std::vector<V> v{{-1, -1, .5f, .5f}, {1, -1, .5f, .5f}, {1, 1, .5f, .5f},
                     {-1, -1, .5f, .5f}, {1, 1, .5f, .5f},  {-1, 1, .5f, .5f}};
    auto vb =
        d.createBuffer({v.size() * sizeof(V), BufferUsage::Vertex, Memory::DeviceLocal, "mask fixture"}, bytes(v));
    std::vector<uint8_t> atlas(16, 255), mask(16, 64);
    for (size_t i = 0; i < 16; i += 4)
    {
        atlas[i + 3] = 128;
        mask[i + 3] = 255;
    }
    auto t = d.createTexture({2, 2, 1, 1, Format::RGBA8, TextureUsage::Sampled, "alpha"}, bytes(atlas));
    auto m = d.createTexture({2, 2, 1, 1, Format::RGBA8, TextureUsage::Sampled, "mask"}, bytes(mask));
    PipelineDesc pd;
    pd.vertex = shader("live2d", "vs", d.backend());
    pd.pixel = shader("live2d", "ps", d.backend());
    pd.constants = 80;
    pd.stride = sizeof(V);
    pd.attributes = {{"POSITION", 0, 0, 0, VertexFormat::Float2}, {"TEXCOORD", 0, 1, 8, VertexFormat::Float2}};
    pd.bindings = {{0, BindingType::Texture}, {1, BindingType::Texture}, {8, BindingType::Sampler}};
    pd.colors = {Format::RGBA8};
    pd.depthTest = pd.depthWrite = false;
    pd.blend = true;
    pd.blending.sourceColor = BlendFactor::One;
    auto p = d.createPipeline(pd);
    Binding bindings[2]{{0, t}, {1, m}};
    auto group = d.createBindings(p, bindings);
    for (int inverted = 0; inverted < 2; ++inverted)
    {
        std::array<float, 20> constants{1, 1, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, float(inverted), 0, 1, 1, 0, 0};
        auto c = d.createCommands();
        c->transition(vb, BufferState::Vertex);
        c->transition(target, ResourceState::ColorWrite);
        Rendering r;
        r.colors = {{target, {.2f, .4f, .6f, .8f}}};
        c->beginRendering(r);
        c->setPipeline(p);
        c->setBindings(group);
        c->setConstants(bytes(constants));
        c->setVertexBuffer(vb, sizeof(V));
        c->draw(6);
        c->endRendering();
        c->close();
        d.graphicsQueue().submit(*c);
        auto pixels = d.readTexture(target);
        float alpha = (128.f / 255) * (inverted ? 64.f / 255 : 1 - 64.f / 255);
        for (int k = 0; k < 4; ++k)
        {
            float bg[4]{.2f, .4f, .6f, .8f};
            float expected = alpha + bg[k] * (1 - alpha);
            require(std::abs(pixels[(8 * 16 + 8) * 4 + k] / 255.f - expected) < .01,
                    "Live2D alpha/inverse mask fixture mismatch");
        }
    }
    d.destroy(group);
    d.destroy(p);
    d.destroy(t);
    d.destroy(m);
    d.destroy(vb);
    d.destroy(target);
    std::cout << "upload ring reuse, premult/add/multiply/mask blend, inverse clipping: PASS\n";
}
void exercise(RenderDevice &d)
{
    std::cout << "adapter: " << d.name() << '\n';
    std::vector<uint32_t> source(256);
    for (uint32_t i = 0; i < source.size(); ++i)
        source[i] = i * 51 + 7;
    auto b = d.createBuffer(
        {1024, BufferUsage::CopySource | BufferUsage::CopyDestination, Memory::DeviceLocal, "copy fixture"},
        bytes(source));
    source[7] = 999;
    d.writeBuffer(b, bytes(source[7]), 28);
    auto copy = d.readBuffer(b, 1024);
    require(std::memcmp(copy.data(), source.data(), 1024) == 0, "buffer upload/readback mismatch");
    auto transient = d.createBuffer(
        {1024, BufferUsage::CopyDestination | BufferUsage::CopySource, Memory::DeviceLocal, "lifetime fixture"});
    auto cmd = d.createCommands();
    cmd->transition(b, BufferState::CopySource);
    cmd->transition(transient, BufferState::CopyDestination);
    cmd->copyBuffer(b, transient, 1024);
    cmd->close();
    auto ticket = d.graphicsQueue().submit(*cmd);
    d.destroy(b);
    d.destroy(transient);
    d.graphicsQueue().fence().wait(ticket);
    cmd->reset();
    bool stale = false;
    try
    {
        cmd->transition(b, BufferState::CopySource);
    }
    catch (const std::invalid_argument &)
    {
        stale = true;
    }
    require(stale, "stale resource was accepted");
    cmd->close();
    PipelineDesc cp;
    cp.compute = shader("compute", "cs", d.backend());
    cp.bindings = {
        {1, BindingType::UniformBuffer}, {2, BindingType::StorageBufferWrite}, {3, BindingType::StorageBufferRead}};
    auto pipeline = d.createPipeline(cp);
    auto output =
        d.createBuffer({512, BufferUsage::Storage | BufferUsage::CopySource, Memory::DeviceLocal, "compute output"});
    std::array<uint32_t, 4> parameters{23, 0, 0, 0};
    auto uniform = d.createBuffer({16, BufferUsage::Uniform, Memory::Upload, "uniform"}, bytes(parameters));
    parameters[0] = 29;
    d.writeBuffer(uniform, bytes(parameters));
    std::vector<uint32_t> inputs(128);
    for (uint32_t i = 0; i < 128; ++i)
        inputs[i] = i ^ 31;
    auto input = d.createBuffer({512, BufferUsage::Storage, Memory::DeviceLocal, "storage input"}, bytes(inputs));
    std::array<Binding, 3> bindings{Binding{1, {}, uniform, 0, 16}, Binding{2, {}, output, 0, 512, 4},
                                    Binding{3, {}, input, 0, 512, 4}};
    auto group = d.createBindings(pipeline, bindings);
    cmd->reset();
    cmd->transition(output, BufferState::StorageReadWrite);
    cmd->transition(uniform, BufferState::UniformRead);
    cmd->transition(input, BufferState::ShaderRead);
    cmd->setPipeline(pipeline);
    cmd->setBindings(group);
    cmd->dispatch(2);
    cmd->close();
    ticket = d.graphicsQueue().submit(*cmd);
    d.destroy(group);
    d.destroy(pipeline);
    d.destroy(uniform);
    d.destroy(input);
    auto values = d.readBuffer(output, 512);
    for (uint32_t i = 0; i < 128; ++i)
    {
        uint32_t v;
        std::memcpy(&v, values.data() + i * 4, 4);
        require(v == i * 17 + 11 + 29 + (i ^ 31), "compute result mismatch");
    }
    d.destroy(output);
    std::cout << "buffer copy, stale handles, in-flight lifetime, compute: PASS\n";
    std::vector<Vertex> vertices = {{{-.75f, -.75f, .25f}, {0, 0, 1}, {1, 1, 1, 1}, {0, 1}},
                                    {{.75f, -.75f, .25f}, {0, 0, 1}, {1, 1, 1, 1}, {1, 1}},
                                    {{.75f, .75f, .25f}, {0, 0, 1}, {1, 1, 1, 1}, {1, 0}},
                                    {{-.75f, .75f, .25f}, {0, 0, 1}, {1, 1, 1, 1}, {0, 0}}};
    std::vector<uint32_t> indices = {0, 1, 2, 0, 2, 3};
    auto vb = d.createBuffer({sizeof(Vertex) * vertices.size(), BufferUsage::Vertex, Memory::DeviceLocal, "vertices"},
                             bytes(vertices));
    auto ib = d.createBuffer({indices.size() * 4, BufferUsage::Index, Memory::DeviceLocal, "indices"}, bytes(indices));
    std::vector<uint8_t> pixels(4 * 4 * 4);
    for (size_t i = 0; i < pixels.size(); i += 4)
    {
        pixels[i] = 128;
        pixels[i + 1] = 64;
        pixels[i + 2] = 192;
        pixels[i + 3] = 255;
    }
    auto texture =
        d.createTexture({4, 4, 3, 1, Format::RGBA8Srgb, TextureUsage::Sampled, "sRGB fixture"}, bytes(pixels));
    DrawIndexedArguments args{6, 2, 0, 0, 0};
    auto indirect = d.createBuffer({sizeof(args), BufferUsage::Indirect, Memory::DeviceLocal, "indirect"}, bytes(args));
    auto bgra = d.createTexture(
        {4, 4, 1, 1, Format::BGRA8, TextureUsage::Sampled | TextureUsage::CopySource, "BGRA upload"}, bytes(pixels));
    auto bgraPixels = d.readTexture(bgra);
    require(bgraPixels == pixels, "BGRA upload/readback channel mismatch");
    d.destroy(bgra);
    auto target =
        d.createTexture({128, 128, 1, 1, Format::RGBA8,
                         TextureUsage::Color | TextureUsage::CopySource | TextureUsage::Sampled, "offscreen target"});
    auto depth =
        d.createTexture({128, 128, 1, 1, Format::Depth32, TextureUsage::Depth | TextureUsage::Sampled, "depth"});
    PipelineDesc pd;
    pd.vertex = shader("scene", "vs", d.backend());
    pd.pixel = shader("scene", "ps", d.backend());
    pd.stride = sizeof(Vertex);
    pd.constants = sizeof(PC);
    pd.colors = {Format::RGBA8};
    pd.depth = Format::Depth32;
    pd.attributes = {{"POSITION", 0, 0, 0, VertexFormat::Float3},
                     {"NORMAL", 0, 1, 12, VertexFormat::Float3},
                     {"COLOR", 0, 2, 24, VertexFormat::Float4},
                     {"TEXCOORD", 0, 3, 40, VertexFormat::Float2}};
    pd.bindings = {{0, BindingType::Texture}, {8, BindingType::Sampler}};
    pipeline = d.createPipeline(pd);
    Binding tex{0, texture};
    group = d.createBindings(pipeline, std::span(&tex, 1));
    cmd->reset();
    cmd->transition(vb, BufferState::Vertex);
    cmd->transition(ib, BufferState::Index);
    cmd->transition(indirect, BufferState::Indirect);
    rme::FrameGraph graph;
    auto colorResource = graph.importTexture("color", target);
    auto depthResource = graph.importTexture("depth", depth);
    graph.addPass(
        "indexed depth",
        {rme::FrameGraph::write(colorResource), rme::FrameGraph::write(depthResource, ResourceState::DepthWrite)},
        [&](CommandList &base) {
            auto &c = static_cast<GraphicsCommandList &>(base);
            Rendering r;
            r.colors = {{target, {.01f, .02f, .03f, 1}}};
            r.depth = depth;
            c.beginRendering(r);
            c.setPipeline(pipeline);
            c.setBindings(group);
            c.setVertexBuffer(vb, sizeof(Vertex));
            c.setIndexBuffer(ib);
            PC pc;
            c.setConstants(bytes(pc));
            c.drawIndexedIndirect(indirect);
            pc.mvp[14] = .5f;
            pc.tint[0] = 0;
            pc.tint[2] = 0;
            c.setConstants(bytes(pc));
            c.drawIndexed(6);
            c.endRendering();
        });
    graph.exportTexture(colorResource, ResourceState::ShaderRead);
    std::string error;
    require(graph.compile(error), error.c_str());
    graph.execute(*cmd);
    cmd->close();
    ticket = d.graphicsQueue().submit(*cmd);
    d.destroy(vb);
    d.destroy(ib);
    d.destroy(indirect);
    d.destroy(texture);
    d.destroy(group);
    d.destroy(pipeline);
    auto image = d.readTexture(target);
    auto at = (64 * 128 + 64) * 4;
    require(std::abs(int(image[at]) - 55) <= 2 && std::abs(int(image[at + 1]) - 13) <= 2 &&
                std::abs(int(image[at + 2]) - 134) <= 2,
            "sRGB sampling or indexed/depth rendering mismatch");
    std::cout << "indexed/instanced/indirect draw, texture mip upload, sRGB, depth, FrameGraph: PASS\n";
    // A depth SRV uses a typeless D3D12 resource and a read-only depth layout in Vulkan.
    PipelineDesc depthPost;
    depthPost.vertex = shader("fullscreen", "vs", d.backend());
    depthPost.pixel = shader("fullscreen", "ps", d.backend());
    depthPost.colors = {Format::RGBA8};
    depthPost.depthTest = depthPost.depthWrite = false;
    depthPost.bindings = {{0, BindingType::Texture}, {8, BindingType::Sampler, {Filter::Nearest, Address::Clamp}}};
    auto depthPipeline = d.createPipeline(depthPost);
    Binding depthBinding{0, depth};
    auto depthGroup = d.createBindings(depthPipeline, std::span(&depthBinding, 1));
    cmd->reset();
    cmd->transition(depth, ResourceState::DepthRead);
    cmd->transition(target, ResourceState::ColorWrite);
    Rendering depthRender;
    depthRender.colors = {{target}};
    cmd->beginRendering(depthRender);
    cmd->setPipeline(depthPipeline);
    cmd->setBindings(depthGroup);
    cmd->draw(3);
    cmd->endRendering();
    cmd->transition(target, ResourceState::ShaderRead);
    cmd->close();
    d.graphicsQueue().submit(*cmd);
    auto depthImage = d.readTexture(target);
    require(std::abs(int(depthImage[at]) - 64) <= 1, "depth texture sampling mismatch");
    d.destroy(depthGroup);
    d.destroy(depthPipeline);
    std::cout << "depth texture read: PASS\n";

    PipelineDesc post;
    post.vertex = shader("fullscreen", "vs", d.backend());
    post.pixel = shader("fullscreen", "ps", d.backend());
    post.colors = {d.backbufferFormat()};
    post.depthTest = post.depthWrite = false;
    post.bindings = {{0, BindingType::Texture}, {8, BindingType::Sampler}};
    auto presentPipeline = d.createPipeline(post);
    tex.texture = target;
    group = d.createBindings(presentPipeline, std::span(&tex, 1));
    for (int i = 0; i < 28; ++i)
    {
        if (i == 14)
            d.resize(192, 144);
        auto f = d.beginFrame();
        require(bool(f), "frame acquisition failed");
        f.commands->transition(f.color, ResourceState::ColorWrite);
        Rendering r;
        r.colors = {{f.color}};
        f.commands->beginRendering(r);
        f.commands->setPipeline(presentPipeline);
        f.commands->setBindings(group);
        f.commands->draw(3);
        f.commands->endRendering();
        d.endFrame(f);
    }
    d.graphicsQueue().waitIdle();
    d.destroy(group);
    d.destroy(presentPipeline);
    d.destroy(target);
    d.destroy(depth);
    cmd.reset();
    extensions(d);
    d.graphicsQueue().waitIdle();
    require(d.validationErrors() == 0, "backend validation reported errors");
    std::cout << "present, two frames in flight, resize, native validation: PASS\n";
}
int main(int argc, char **argv)
{
    try
    {
        Backend b = argc > 1 && std::string(argv[1]) == "d3d12" ? Backend::D3D12 : Backend::Vulkan;
        WNDCLASSW wc{};
        wc.lpfnWndProc = windowProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"RME_RHI_Test";
        RegisterClassW(&wc);
        HWND hwnd = CreateWindowW(wc.lpszClassName, L"RHI validation", WS_OVERLAPPEDWINDOW, 0, 0, 144, 144, nullptr,
                                  nullptr, wc.hInstance, nullptr);
        require(hwnd != nullptr, "window creation failed");
        DeviceDesc desc{hwnd, 128, 128, true, false};
        {
            auto device = b == Backend::Vulkan ? createVulkanDevice(desc) : createD3D12Device(desc);
            exercise(*device);
        }
        DestroyWindow(hwnd);
        std::cout << "ALL RHI GPU CHECKS PASSED\n";
        return 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
