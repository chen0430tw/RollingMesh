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
std::vector<uint8_t> shader(const std::string &dir, const char *stage, Backend b,const char*name="mmd_lit")
{
    std::ifstream f(std::filesystem::u8path(dir + "/"+name+"." + stage + (b == Backend::Vulkan ? ".vk" : ".dx")), std::ios::binary);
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
    Buffer indices{},lightBuffer{},fallbackSun{},sunBuffer{};Texture sunTexture{};
    rs::LightData lightData{};
    Pipeline pipelines[2][2]{}, edge{},shadow{};
    Format target;
    Texture white{}, black{}, toon{};
    std::map<std::string, Texture> textures;
    std::map<std::pair<uint64_t, uint32_t>, BindingGroup> groups;
    Impl(RenderDevice &dev, Model &m, const std::string &dir,Format color)
        : d(dev), model(m), ring(dev, m.vertices().size() * sizeof(Vertex)),target(color)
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
        if(color==Format::RGBA16Float){std::array<float,20> disabled{};disabled[19]=-1;fallbackSun=d.createBuffer({sizeof(disabled),BufferUsage::Uniform,Memory::DeviceLocal,"disabled MMD sun"},bytes(disabled));}
        PipelineDesc p;
        p.vertex = shader(dir, "vs", d.backend());
        p.pixel = shader(dir, "ps", d.backend(),color==Format::RGBA16Float?"mmd_hdr":"mmd_lit");
        p.constants = sizeof(Constants);
        p.colors = {color};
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
        if(color==Format::RGBA16Float){p.bindings.push_back({5,BindingType::Texture});p.bindings.push_back({6,BindingType::UniformBuffer});p.bindings.push_back({7,BindingType::Sampler,{Filter::Nearest,Address::Clamp}});}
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
        p.colors.clear();p.cull=Cull::None;p.blend=false;p.depthWrite=true;p.pixel=shader(dir,"ps",d.backend(),"mmd_depth");shadow=d.createPipeline(p);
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
        d.destroy(edge);d.destroy(shadow);
        for (auto &[path, t] : textures)
            d.destroy(t);
        d.destroy(white);
        d.destroy(black);
        d.destroy(toon);
        d.destroy(indices);
        d.destroy(lightBuffer);if(fallbackSun)d.destroy(fallbackSun);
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
        std::vector<Binding> b{{4,{},lightBuffer,0,sizeof(lightData)},{0, load(m.texture, white)},
                     {1, load(m.toon, m.toon.empty() ? white : toon)},
                     {2, load(m.sphere, m.sphereMode == 2 ? black : white)}};
        if(target==Format::RGBA16Float){bool receive=p!=shadow&&sunTexture;b.push_back({5,receive?sunTexture:white});b.push_back({6,{},receive?sunBuffer:fallbackSun,0,80});}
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
Renderer::Renderer(RenderDevice&d,Model&m,const std::string&dir):Renderer(d,m,dir,Format::RGBA8){}
Renderer::Renderer(RenderDevice &d, Model &m, const std::string &dir,Format color) : impl(std::make_unique<Impl>(d, m, dir,color))
{
}
Renderer::~Renderer() = default;
void Renderer::drawShadow(GraphicsCommandList&c,const float*vp){for(auto&s:impl->model.surfaces()){auto&m=impl->model.materials()[s.material];if(m.diffuse[3]<=0||!s.indexCount)continue;Constants pc{};std::copy_n(vp,16,pc.mvp);pc.diffuse=m.diffuse;c.setPipeline(impl->shadow);c.setBindings(impl->bindings(impl->shadow,s.material));c.setConstants(bytes(pc));c.setVertexBuffer(impl->vertices.buffer,sizeof(Vertex),impl->vertices.offset);c.setIndexBuffer(impl->indices);c.drawIndexed(s.indexCount,1,s.firstIndex);}}
void Renderer::setSunShadow(Texture texture,Buffer buffer){
    if(bool(texture)!=bool(buffer))throw std::invalid_argument("MMD sun requires both depth and projection resources");
    if(texture&&impl->target!=Format::RGBA16Float)throw std::invalid_argument("shared sun reception requires the MMD HDR pipeline");
    if(texture==impl->sunTexture&&buffer==impl->sunBuffer)return;
    for(auto [key,group]:impl->groups)impl->d.destroy(group);impl->groups.clear();impl->sunTexture=texture;impl->sunBuffer=buffer;
}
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
    if(impl->fallbackSun)c.transition(impl->fallbackSun,BufferState::UniformRead);
    if(impl->sunBuffer)c.transition(impl->sunBuffer,BufferState::UniformRead);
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
    if (!effect && !colors.empty() && (colors.size() != 1 || colors[0] != impl->target))
        throw std::invalid_argument(
            "native MMD drawing requires one RGBA8 target; map an object effect for other offscreen layouts");
    for (int alpha = 0; alpha < 2; ++alpha)
        for (auto &surface : impl->model.surfaces())
            if ((impl->model.materials()[surface.material].diffuse[3] < .999f) == bool(alpha))
                impl->draw(c, surface, vp, eye, false, effect, colors, pass);
}
void Renderer::addPasses(FrameGraph &graph, FrameGraph::Resource color, Texture target, FrameGraph::Resource depth,
                         Texture z, const float *vp, Vec3 eye, bool clear, bool outlines,std::optional<FrameGraph::Resource> sun)
{
    std::array<float, 16> matrix;
    std::copy(vp, vp + 16, matrix.data());
    std::vector<FrameGraph::Use> uses{FrameGraph::write(color),FrameGraph::write(depth,ResourceState::DepthWrite)};
    if(impl->sunTexture){if(!sun)throw std::invalid_argument("MMD sun receiver needs its FrameGraph shadow resource");uses.push_back(FrameGraph::read(*sun,ResourceState::DepthRead));}
    graph.addPass("MMD character", std::move(uses),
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
                                  impl->draw(c, surface, matrix.data(), eye, false,nullptr,std::array<Format,1>{impl->target});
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
