#include "rme/mmd/MmdRenderer.hpp"
#include "../../third_party/stb/stb_image.h"
#include "rme/asset/AssetImport.hpp"
#include "rme/mmd/MmdEffect.hpp"
#include "rme/rhi/UploadRing.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <tuple>
namespace rme::mmd
{
using namespace rhi;
namespace
{
struct Constants
{
    float mvp[16];
    std::array<float, 4> diffuse, specular, ambient, params, textureMul, textureAdd, sphereMul, sphereAdd, toonMul,
        toonAdd, eye;
};
static_assert(sizeof(Constants) == 240);
std::vector<uint8_t> shader(const std::string &dir, const char *stage, Backend b)
{
    std::ifstream f(dir + "/mmd_lit." + stage + (b == Backend::Vulkan ? ".vk" : ".dx"), std::ios::binary);
    if (!f)
        throw std::runtime_error("missing MMD shader");
    return {std::istreambuf_iterator<char>(f), {}};
}
} // namespace
struct Renderer::Impl
{
    RenderDevice &d;
    Effect *effect = nullptr;
    Model &model;
    UploadRing ring;
    UploadRing::Allocation vertices{};
    Buffer indices{},lightBuffer{};
    rs::LightData lightData{};
    Pipeline pipelines[2][2]{}, edge{};
    Texture white{}, black{}, toon{};
    std::map<std::string, Texture> textures;
    std::map<std::pair<uint64_t, uint32_t>, BindingGroup> groups;
    Impl(RenderDevice &dev, Model &m, const std::string &dir)
        : d(dev), model(m), ring(dev, m.vertices().size() * sizeof(Vertex))
    {
        indices = d.createBuffer({m.indices().size() * 4, BufferUsage::Index, Memory::DeviceLocal, "MMD indices"},
                                 bytes(m.indices()));
        std::vector<uint8_t> pixel(16, 255);
        white = d.createTexture({2, 2, 1, 1, Format::RGBA8, TextureUsage::Sampled, "white"}, bytes(pixel));
        for (size_t i = 0; i < pixel.size(); i += 4)
            pixel[i] = pixel[i + 1] = pixel[i + 2] = 0;
        black = d.createTexture({2, 2, 1, 1, Format::RGBA8, TextureUsage::Sampled, "black"}, bytes(pixel));
        std::vector<uint8_t> ramp(64 * 4, 255);
        for (int i = 0; i < 64; ++i)
            if (i < 31)
                ramp[i * 4] = ramp[i * 4 + 1] = ramp[i * 4 + 2] = 180;
        toon = d.createTexture({1, 64, 1, 1, Format::RGBA8, TextureUsage::Sampled, "fallback toon"}, bytes(ramp));
        lightData=rs::Lighting{}.data();lightBuffer=d.createBuffer({sizeof(lightData),BufferUsage::Uniform,Memory::DeviceLocal,"MMD lights"},bytes(lightData));
        PipelineDesc p;
        p.vertex = shader(dir, "vs", d.backend());
        p.pixel = shader(dir, "ps", d.backend());
        p.constants = sizeof(Constants);
        p.colors = {Format::RGBA8};
        p.depth = Format::Depth32;
        p.stride = sizeof(Vertex);
        p.blend = true;
        p.attributes = {{"POSITION", 0, 0, offsetof(Vertex, position), VertexFormat::Float3},
                        {"NORMAL", 0, 1, offsetof(Vertex, normal), VertexFormat::Float3},
                        {"TEXCOORD", 0, 2, offsetof(Vertex, uv), VertexFormat::Float2}};
        p.bindings = {{4, BindingType::UniformBuffer},{0, BindingType::Texture},
                      {1, BindingType::Texture},
                      {2, BindingType::Texture},
                      {8, BindingType::Sampler, {Filter::Linear, Address::Repeat}}};
        for (int alpha = 0; alpha < 2; ++alpha)
            for (int both = 0; both < 2; ++both)
            {
                p.cull = both ? Cull::None : Cull::Back;
                p.depthWrite = alpha == 0;
                pipelines[alpha][both] = d.createPipeline(p);
            }
        p.cull = Cull::Front;
        p.depthWrite = false;
        edge = d.createPipeline(p);
        for (auto &material : model.materials())
        {
            load(material.texture, white);
            load(material.toon, material.toon.empty() ? white : toon);
            load(material.sphere, material.sphereMode == 2 ? black : white);
        }
    }
    ~Impl()
    {
        d.graphicsQueue().waitIdle();
        for (auto [key, g] : groups)
            d.destroy(g);
        for (auto &a : pipelines)
            for (auto p : a)
                d.destroy(p);
        d.destroy(edge);
        for (auto &[path, t] : textures)
            d.destroy(t);
        d.destroy(white);
        d.destroy(black);
        d.destroy(toon);
        d.destroy(indices);
        d.destroy(lightBuffer);
    }
    Texture load(const std::string &path, Texture fallback)
    {
        if (path.empty())
            return fallback;
        auto it = textures.find(path);
        if (it != textures.end())
            return it->second;
        auto filename = std::filesystem::u8path(path);
        if (!std::filesystem::is_regular_file(filename))
        {
            std::fprintf(stderr, "[MMD] missing optional texture: %s\n", path.c_str());
            return fallback;
        }
        std::ifstream f(filename, std::ios::binary);
        std::vector<uint8_t> data{std::istreambuf_iterator<char>(f), {}};
        int w = 0, h = 0, n = 0;
        std::vector<uint8_t> rgba;
        auto ext = filename.extension().string();
        for (auto &c : ext)
            c = char(std::tolower(static_cast<unsigned char>(c)));
        if (ext == ".dds")
        {
            auto tex = rme::loadDds(path);
            w = tex.width;
            h = tex.height;
            rgba = std::move(tex.rgba);
        }
        else
        {
            auto px = stbi_load_from_memory(data.data(), int(data.size()), &w, &h, &n, 4);
            if (px)
            {
                rgba.assign(px, px + size_t(w) * h * 4);
                stbi_image_free(px);
            }
        }
        if (rgba.empty())
            throw std::runtime_error("cannot decode MMD texture: " + path);
        uint32_t levels = 1;
        for (int size = std::max(w, h); size > 1; size /= 2)
            ++levels;
        auto t = d.createTexture({uint32_t(w), uint32_t(h), levels, 1, Format::RGBA8, TextureUsage::Sampled, path},
                                 bytes(rgba));
        textures[path] = t;
        return t;
    }
    BindingGroup bindings(Pipeline p, uint32_t index)
    {
        auto key = std::make_pair(p.value, index);
        auto it = groups.find(key);
        if (it != groups.end())
            return it->second;
        auto &m = model.materials()[index];
        Binding b[4]{{4,{},lightBuffer,0,sizeof(lightData)},{0, load(m.texture, white)},
                     {1, load(m.toon, m.toon.empty() ? white : toon)},
                     {2, load(m.sphere, m.sphereMode == 2 ? black : white)}};
        auto g = d.createBindings(p, b);
        groups[key] = g;
        return g;
    }
    void draw(GraphicsCommandList &c, const Surface &surface, const float *vp, Vec3 eye, bool outline,
              Effect *overrideEffect = nullptr, std::span<const Format> colors = {}, uint32_t pass = ~0u)
    {
        auto &m = model.materials()[surface.material];
        if (m.diffuse[3] <= 0 || !surface.indexCount || outline && !m.outline)
            return;
        auto activeEffect = overrideEffect ? overrideEffect : effect;
        if (activeEffect && !outline)
        {
            c.setVertexBuffer(vertices.buffer, sizeof(Vertex), vertices.offset);
            c.setIndexBuffer(indices);
            activeEffect->drawObject(c, surface, m, load(m.texture, white), load(m.toon, m.toon.empty() ? white : toon),
                                     load(m.sphere, m.sphereMode == 2 ? black : white), vp, eye, model.time(), colors,
                                     pass);
            return;
        }
        auto p = outline ? edge : pipelines[m.diffuse[3] < .999f][m.doubleSided];
        Constants pc{};
        std::copy(vp, vp + 16, pc.mvp);
        pc.diffuse = outline ? m.edge : m.diffuse;
        pc.specular = m.specular;
        pc.ambient = m.ambient;
        pc.params = {float(m.sphereMode), outline ? 1.f : 0.f, std::min(m.edgeSize * .003f, .012f), 0};
        pc.textureMul = m.textureMul;
        pc.textureAdd = m.textureAdd;
        pc.sphereMul = m.sphereMul;
        pc.sphereAdd = m.sphereAdd;
        pc.toonMul = m.toonMul;
        pc.toonAdd = m.toonAdd;
        pc.eye = {eye.x, eye.y, eye.z, 0};
        c.setPipeline(p);
        c.setBindings(bindings(p, surface.material));
        c.setConstants(bytes(pc));
        c.setVertexBuffer(vertices.buffer, sizeof(Vertex), vertices.offset);
        c.setIndexBuffer(indices);
        c.drawIndexed(surface.indexCount, 1, surface.firstIndex);
    }
};
Renderer::Renderer(RenderDevice &d, Model &m, const std::string &dir) : impl(std::make_unique<Impl>(d, m, dir))
{
}
Renderer::~Renderer() = default;
void Renderer::setLighting(const rs::Lighting &s){auto next=s.data();if(std::memcmp(&next,&impl->lightData,sizeof(next))){impl->d.writeBuffer(impl->lightBuffer,bytes(next));impl->lightData=next;}}
void Renderer::setEffect(Effect *e)
{
    if (e && !e->objectEffect())
        throw std::invalid_argument("MME material effect must be an object effect");
    impl->effect = e;
}
void Renderer::prepare(GraphicsCommandList &c)
{
    c.transition(impl->lightBuffer,BufferState::UniformRead);
    impl->ring.begin();
    impl->vertices = impl->ring.upload(bytes(impl->model.vertices()));
    c.transition(impl->vertices.buffer, BufferState::Vertex);
    c.transition(impl->indices, BufferState::Index);
}
void Renderer::drawGeometry(GraphicsCommandList &c, const float *vp, Vec3 eye, Effect *effect,
                            std::span<const Format> colors, uint32_t pass)
{
    if (!impl->vertices.buffer)
        throw std::logic_error("MMD geometry must be prepared before offscreen drawing");
    if (!effect && !colors.empty() && (colors.size() != 1 || colors[0] != Format::RGBA8))
        throw std::invalid_argument(
            "native MMD drawing requires one RGBA8 target; map an object effect for other offscreen layouts");
    for (int alpha = 0; alpha < 2; ++alpha)
        for (auto &surface : impl->model.surfaces())
            if ((impl->model.materials()[surface.material].diffuse[3] < .999f) == bool(alpha))
                impl->draw(c, surface, vp, eye, false, effect, colors, pass);
}
void Renderer::addPasses(FrameGraph &graph, FrameGraph::Resource color, Texture target, FrameGraph::Resource depth,
                         Texture z, const float *vp, Vec3 eye, bool clear, bool outlines)
{
    std::array<float, 16> matrix;
    std::copy(vp, vp + 16, matrix.data());
    graph.addPass("MMD character", {FrameGraph::write(color), FrameGraph::write(depth, ResourceState::DepthWrite)},
                  [this, target, z, matrix, eye, clear, outlines](CommandList &base) {
                      auto &c = static_cast<GraphicsCommandList &>(base);
                      Rendering r;
                      r.colors = {{target, {.18f, .21f, .28f, 1}, clear}};
                      r.depth = z;
                      r.clearDepthEnabled = clear;
                      c.beginRendering(r);
                      for (int alpha = 0; alpha < 2; ++alpha)
                          for (auto &surface : impl->model.surfaces())
                              if ((impl->model.materials()[surface.material].diffuse[3] < .999f) == bool(alpha))
                                  impl->draw(c, surface, matrix.data(), eye, false);
                      if (outlines)
                          for (auto &surface : impl->model.surfaces())
                              impl->draw(c, surface, matrix.data(), eye, true);
                      c.endRendering();
                  });
}
void Renderer::submitted(uint64_t fence)
{
    impl->ring.submitted(fence);
}
} // namespace rme::mmd
