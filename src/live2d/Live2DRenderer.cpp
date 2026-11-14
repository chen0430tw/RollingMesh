#include "rme/live2d/Live2DRenderer.hpp"
#include "rme/rhi/UploadRing.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>
#include <numeric>
#include <stdexcept>
#include <tuple>
namespace rme::live2d
{
using namespace rhi;
namespace
{
struct Constants
{
    std::array<float, 4> transform, multiply, screen, material, clipTransform;
};
std::vector<uint8_t> shader(const std::string &dir, const char *stage, Backend b)
{
    std::ifstream f(dir + "/live2d." + stage + (b == Backend::Vulkan ? ".vk" : ".dx"), std::ios::binary);
    if (!f)
        throw std::runtime_error("missing Live2D shader");
    return {std::istreambuf_iterator<char>(f), {}};
}
} // namespace
struct Renderer::Impl
{
    RenderDevice &device;
    Model &model;
    UploadRing ring;
    UploadRing::Allocation allocation{};
    Buffer indices{};
    std::vector<Texture> textures, masks;
    Texture white{};
    Pipeline normal[3][2]{}, maskPipeline{};
    std::map<std::tuple<uint64_t, uint32_t, int>, BindingGroup> groups;
    std::vector<uint32_t> order;
    std::vector<std::array<float, 4>> clipTransforms;
    Impl(RenderDevice &d, Model &m, const std::string &dir, uint32_t maskSize)
        : device(d), model(m), ring(d, std::max<uint64_t>(256, m.vertices().size() * sizeof(Vertex)))
    {
        if (!maskSize || maskSize > 4096)
            throw std::invalid_argument("invalid Live2D mask resolution");
        indices = d.createBuffer(
            {m.indices().size() * sizeof(uint16_t), BufferUsage::Index, Memory::DeviceLocal, "Live2D static indices"},
            bytes(m.indices()));
        std::vector<uint8_t> pixel(16, 255);
        white = d.createTexture({2, 2, 1, 1, Format::RGBA8, TextureUsage::Sampled, "no mask"}, bytes(pixel));
        // Match Cubism's UI color convention: atlas bytes and target use UNORM, not PBR lighting/tonemap.
        for (auto &t : m.textures())
        {
            uint32_t levels = 1;
            for (uint32_t n = std::max(t.width, t.height); n > 1; n /= 2)
                ++levels;
            textures.push_back(d.createTexture(
                {t.width, t.height, levels, 1, Format::RGBA8, TextureUsage::Sampled, "Live2D atlas"}, bytes(t.pixels)));
        }
        for (size_t i = 0; i < m.masks().size(); ++i)
            masks.push_back(d.createTexture({maskSize, maskSize, 1, 1, Format::RGBA8,
                                             TextureUsage::Color | TextureUsage::Sampled, "Live2D clip mask"}));
        PipelineDesc p;
        p.vertex = shader(dir, "vs", d.backend());
        p.pixel = shader(dir, "ps", d.backend());
        p.colors = {Format::RGBA8};
        p.constants = sizeof(Constants);
        p.stride = sizeof(Vertex);
        p.depthTest = p.depthWrite = false;
        p.blend = true;
        p.attributes = {{"POSITION", 0, 0, 0, VertexFormat::Float2}, {"TEXCOORD", 0, 1, 8, VertexFormat::Float2}};
        p.bindings = {{0, BindingType::Texture},
                      {1, BindingType::Texture},
                      {8, BindingType::Sampler, {Filter::Linear, Address::Clamp}}};
        for (int mode = 0; mode < 3; ++mode)
            for (int cull = 0; cull < 2; ++cull)
            {
                p.cull = cull ? Cull::Back : Cull::None;
                p.blending.sourceColor = mode == 2 ? BlendFactor::DestinationColor : BlendFactor::One;
                p.blending.destinationColor = mode == 1 ? BlendFactor::One : BlendFactor::InverseSourceAlpha;
                p.blending.sourceAlpha = mode == 0 ? BlendFactor::One : BlendFactor::Zero;
                p.blending.destinationAlpha = mode == 0 ? BlendFactor::InverseSourceAlpha : BlendFactor::One;
                normal[mode][cull] = d.createPipeline(p);
            }
        p.cull = Cull::None;
        p.blending = {BlendFactor::Zero, BlendFactor::InverseSourceColor, BlendFactor::Zero,
                      BlendFactor::InverseSourceAlpha};
        maskPipeline = d.createPipeline(p);
        clipTransforms.resize(m.masks().size());
        order.resize(m.drawables().size());
        std::iota(order.begin(), order.end(), 0);
    }
    ~Impl()
    {
        device.graphicsQueue().waitIdle();
        for (auto &[key, g] : groups)
            device.destroy(g);
        for (auto &mode : normal)
            for (auto p : mode)
                if (p)
                    device.destroy(p);
        if (maskPipeline)
            device.destroy(maskPipeline);
        for (auto t : masks)
            device.destroy(t);
        for (auto t : textures)
            device.destroy(t);
        if (white)
            device.destroy(white);
        if (indices)
            device.destroy(indices);
    }
    BindingGroup group(Pipeline p, uint32_t texture, int mask)
    {
        auto key = std::make_tuple(p.value, texture, mask);
        auto it = groups.find(key);
        if (it != groups.end())
            return it->second;
        Binding b[2]{{0, textures.at(texture)}, {1, mask < 0 ? white : masks.at(mask)}};
        auto g = device.createBindings(p, b);
        groups[key] = g;
        return g;
    }
    Constants constants(const Drawable &draw, uint32_t width, uint32_t height, bool mask)
    {
        auto b = model.bounds();
        float aspect = float(width) / height;
        float scale = std::min(1.85f / (b[3] - b[1]), 1.85f * aspect / (b[2] - b[0]));
        return {{scale / aspect, scale, -(b[0] + b[2]) * .5f * scale / aspect, -(b[1] + b[3]) * .5f * scale},
                draw.multiply,
                draw.screen,
                {draw.opacity, draw.mask >= 0 ? 1.f : 0.f, draw.inverted ? 1.f : 0.f, mask ? 1.f : 0.f},
                draw.mask < 0 ? std::array<float, 4>{1, 1, 0, 0} : clipTransforms.at(draw.mask)};
    }
    void draw(GraphicsCommandList &c, uint32_t index, uint32_t w, uint32_t h, bool mask, int maskGroup = -1)
    {
        auto &drawable = model.drawables()[index];
        if (!drawable.indexCount)
            return;
        auto p = mask ? maskPipeline : normal[drawable.blend][drawable.cull ? 1 : 0];
        c.setPipeline(p);
        c.setBindings(group(p, drawable.texture, mask ? -1 : drawable.mask));
        auto pc = constants(drawable, w, h, mask);
        if (mask)
            pc.transform = clipTransforms.at(maskGroup);
        c.setConstants(bytes(pc));
        c.setVertexBuffer(allocation.buffer, sizeof(Vertex), allocation.offset);
        c.setIndexBuffer(indices, IndexFormat::UInt16);
        c.drawIndexed(drawable.indexCount, 1, drawable.firstIndex, int32_t(drawable.firstVertex));
    }
};
Renderer::Renderer(RenderDevice &d, Model &m, const std::string &dir, uint32_t maskSize)
    : impl(std::make_unique<Impl>(d, m, dir, maskSize))
{
}
Renderer::~Renderer() = default;
void Renderer::prepare(GraphicsCommandList &c)
{
    auto &p = *impl;
    p.ring.begin();
    p.allocation = p.ring.upload(bytes(p.model.vertices()));
    c.transition(p.allocation.buffer, BufferState::Vertex);
    c.transition(p.indices, BufferState::Index);
    for (size_t i = 0; i < p.clipTransforms.size(); ++i)
    {
        float x0 = 1e10f, y0 = 1e10f, x1 = -1e10f, y1 = -1e10f;
        for (auto &d : p.model.drawables())
            if (d.mask == int(i))
                for (uint32_t k = 0; k < d.vertexCount; ++k)
                {
                    auto &v = p.model.vertices()[d.firstVertex + k];
                    x0 = std::min(x0, v.x);
                    x1 = std::max(x1, v.x);
                    y0 = std::min(y0, v.y);
                    y1 = std::max(y1, v.y);
                }
        float sx = 2 / std::max((x1 - x0) * 1.1f, 1e-5f), sy = 2 / std::max((y1 - y0) * 1.1f, 1e-5f);
        p.clipTransforms[i] = {sx, sy, -(x0 + x1) * .5f * sx, -(y0 + y1) * .5f * sy};
    }
    std::stable_sort(p.order.begin(), p.order.end(),
                     [&](auto a, auto b) { return p.model.drawables()[a].order < p.model.drawables()[b].order; });
}
void Renderer::addPasses(FrameGraph &graph, FrameGraph::Resource target, Texture texture, uint32_t w, uint32_t h,
                         bool clear)
{
    auto &p = *impl;
    std::vector<FrameGraph::Resource> resources;
    for (size_t i = 0; i < p.masks.size(); ++i)
    {
        auto r = graph.importTexture("Live2D mask " + std::to_string(i), p.masks[i]);
        resources.push_back(r);
        graph.addPass("Live2D mask " + std::to_string(i), {FrameGraph::write(r)}, [this, i, w, h](CommandList &base) {
            auto &c = static_cast<GraphicsCommandList &>(base);
            Rendering render;
            render.colors = {{impl->masks[i], {1, 1, 1, 1}}};
            c.beginRendering(render);
            for (auto mesh : impl->model.masks()[i])
                impl->draw(c, mesh, w, h, true, int(i));
            c.endRendering();
        });
    }
    std::vector<FrameGraph::Use> uses{FrameGraph::write(target)};
    for (auto r : resources)
        uses.push_back(FrameGraph::read(r));
    graph.addPass("Live2D model", uses, [this, texture, w, h, clear](CommandList &base) {
        auto &c = static_cast<GraphicsCommandList &>(base);
        Rendering render;
        render.colors = {{texture, {.13f, .16f, .21f, 1}, clear}};
        c.beginRendering(render);
        for (auto mesh : impl->order)
        {
            auto &d = impl->model.drawables()[mesh];
            if (d.visible && d.opacity > 0)
                impl->draw(c, mesh, w, h, false);
        }
        c.endRendering();
    });
}
void Renderer::submitted(uint64_t fence)
{
    impl->ring.submitted(fence);
}
uint32_t Renderer::maskCount() const
{
    return uint32_t(impl->masks.size());
}
} // namespace rme::live2d
