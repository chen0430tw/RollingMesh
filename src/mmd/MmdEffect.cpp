#define NOMINMAX
#include "rme/mmd/MmdEffect.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <set>
#include <stdexcept>
#include <tuple>
#include <windows.h>
namespace rme::mmd
{
using namespace rhi;
namespace
{
void check(bool ok, const std::string &error)
{
    if (!ok)
        throw std::runtime_error("MME: " + error);
}
Format format(const std::string &s)
{
    if (s == "rgba8")
        return Format::RGBA8;
    if (s == "rgba16")
        return Format::RGBA16Float;
    if (s == "rgba32")
        return Format::RGBA32Float;
    throw std::runtime_error("MME: invalid color format");
}
// CreateProcess receives an argument vector encoded with Windows quoting, never a shell command.
std::wstring quoteWindowsArgument(const std::wstring &arg)
{
    std::wstring out = L"\"";
    unsigned slashes = 0;
    for (auto c : arg)
    {
        if (c == L'\\')
        {
            ++slashes;
            continue;
        }
        if (c == L'\"')
        {
            out.append(slashes * 2 + 1, L'\\');
            out += c;
        }
        else
        {
            out.append(slashes, L'\\');
            out += c;
        }
        slashes = 0;
    }
    out.append(slashes * 2, L'\\');
    return out + L"\"";
}
std::filesystem::path compileSource(const std::filesystem::path &source, std::filesystem::path &temporary)
{
    auto extension = source.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return char(std::tolower(c)); });
    if (extension != ".fx")
        return source;
#ifdef RME_MME_PYTHON
    static std::atomic<unsigned> serial{0};
    temporary = std::filesystem::temp_directory_path() /
                ("RME_MME_" + std::to_string(GetCurrentProcessId()) + "_" + std::to_string(serial++));
    std::filesystem::create_directories(temporary);
    auto python = std::filesystem::u8path(RME_MME_PYTHON).wstring();
    std::vector<std::wstring> args{python,
                                   std::filesystem::u8path(RME_MME_TOOL).wstring(),
                                   std::filesystem::absolute(source).wstring(),
                                   L"--output",
                                   temporary.wstring(),
                                   L"--dxc",
                                   std::filesystem::u8path(RME_MME_DXC).wstring(),
                                   L"--vulkan-dxc",
                                   std::filesystem::u8path(RME_MME_VK_DXC).wstring()};
    std::wstring command;
    for (auto &arg : args)
    {
        if (!command.empty())
            command += L' ';
        command += quoteWindowsArgument(arg);
    }
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    check(CreateProcessW(python.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                         &startup, &process),
          "cannot start FX compiler");
    CloseHandle(process.hThread);
    auto wait = WaitForSingleObject(process.hProcess, 120000);
    if (wait != WAIT_OBJECT_0)
    {
        CloseHandle(process.hProcess);
        throw std::runtime_error("MME: shader compiler timeout; source and diagnostics retained at " +
                                 temporary.string());
    }
    DWORD status = 1;
    GetExitCodeProcess(process.hProcess, &status);
    CloseHandle(process.hProcess);
    check(status == 0, "FX compiler rejected the effect; intermediate source at " + temporary.string());
    return temporary / "effect.rmefx";
#else
    throw std::runtime_error("MME: build has no FX compiler; compile to .rmefx first");
#endif
}
std::vector<uint8_t> binary(const std::filesystem::path &p)
{
    std::ifstream f(p, std::ios::binary);
    check(bool(f), "missing shader " + p.string());
    return {std::istreambuf_iterator<char>(f), {}};
}
} // namespace
struct Effect::Impl
{
    RenderDevice &d;
    bool object = false;
    Address address = Address::Clamp;
    Filter filter = Filter::Linear;
    bool mipmaps = true;
    std::map<std::tuple<uint64_t, uint64_t, uint64_t, uint64_t>, BindingGroup> objectGroups;
    struct Parameter
    {
        std::string name, semantic;
        uint32_t count = 0;
        std::array<float, 4> value{};
        bool overridden = false;
    };
    struct Target
    {
        std::string name, format;
        float x = 1, y = 1;
        Texture texture{};
    };
    struct Pass
    {
        std::string name, target;
        Pipeline pipeline{};
        Pipeline variants[2][2]{};
        BindingGroup group{};
        bool clear = false, blend = false;
        std::array<float, 4> color{};
        std::vector<std::pair<uint32_t, std::string>> reads;
    };
    std::vector<Parameter> parameters;
    std::vector<Target> targets;
    std::vector<Pass> passes;
    uint32_t width = 0, height = 0;
    Texture input{}, output{};
    Impl(RenderDevice &device) : d(device)
    {
    }
    void releaseTargets()
    {
        for (auto &p : passes)
        {
            if (p.group)
                d.destroy(p.group);
            p.group = {};
        }
        for (auto &t : targets)
        {
            if (t.texture && t.format != "scene")
                d.destroy(t.texture);
            t.texture = {};
        }
        if (output)
            d.destroy(output);
        output = {};
        width = height = 0;
    }
    ~Impl()
    {
        d.graphicsQueue().waitIdle();
        for (auto &[key, g] : objectGroups)
            d.destroy(g);
        releaseTargets();
        for (auto &p : passes)
        {
            if (p.pipeline)
                d.destroy(p.pipeline);
            for (auto &row : p.variants)
                for (auto v : row)
                    if (v)
                        d.destroy(v);
        }
    }
    void load(const std::string &package)
    {
        auto path = std::filesystem::u8path(package);
        std::ifstream f(path);
        check(bool(f), "cannot open package " + package);
        std::string token;
        unsigned version = 0;
        f >> token >> version;
        object = token == "RME_MME_OBJECT";
        check((object || token == "RME_MME") && version == 1, "unsupported package version");
        size_t sceneCount = 0;
        bool done = false;
        while (f >> token)
        {
            if (token == "sampler")
            {
                std::string mode;
                f >> mode;
                check(mode == "clamp" || mode == "repeat", "invalid sampler mode");
                address = mode == "repeat" ? Address::Repeat : Address::Clamp;
            }
            else if (token == "filter")
            {
                std::string mode;
                f >> mode;
                check(mode == "linear" || mode == "nearest", "invalid filter mode");
                filter = mode == "linear" ? Filter::Linear : Filter::Nearest;
            }
            else if (token == "mips")
            {
                f >> mipmaps;
            }
            else if (token == "constant")
            {
                Parameter p;
                f >> std::quoted(p.name) >> std::quoted(p.semantic) >> p.count;
                for (auto &x : p.value)
                    f >> x;
                check(parameters.size() < 15 && p.count >= 1 && p.count <= 4, "invalid parameter layout");
                check(p.semantic.empty() || p.semantic == "TIME" || p.semantic == "ELAPSEDTIME" ||
                          p.semantic == "VIEWPORTPIXELSIZE" || object,
                      "unsupported parameter semantic");
                for (float v : p.value)
                    check(std::isfinite(v), "nonfinite parameter");
                parameters.push_back(p);
            }
            else if (token == "texture")
            {
                Target t;
                f >> std::quoted(t.name) >> std::quoted(t.format) >> t.x >> t.y;
                check(targets.size() < 8 &&
                          std::none_of(targets.begin(), targets.end(), [&](auto &v) { return v.name == t.name; }),
                      "duplicate/too many textures");
                check(std::isfinite(t.x) && std::isfinite(t.y) && t.x > 0 && t.y > 0 && t.x <= 4 && t.y <= 4,
                      "invalid target ratio");
                if (t.format == "scene")
                    ++sceneCount;
                else if (object)
                    check(t.format == "material" || t.format == "toon" || t.format == "sphere",
                          "invalid material texture semantic");
                else
                    format(t.format);
                targets.push_back(t);
            }
            else if (token == "pass")
            {
                check(passes.size() < 64, "too many passes");
                Pass p;
                std::string fmt;
                unsigned index = 0, src = 0, dst = 0;
                f >> std::quoted(p.name) >> std::quoted(p.target) >> std::quoted(fmt) >> index >> p.clear >> p.blend >>
                    src >> dst;
                for (auto &x : p.color)
                    f >> x;
                check(bool(f), "truncated pass header");
                check(index == passes.size() && src <= 7 && dst <= 7, "invalid pass index/blend state");
                PipelineDesc desc;
                auto suffix = d.backend() == Backend::Vulkan ? ".vk" : ".dx";
                desc.vertex = binary(path.parent_path() / (std::to_string(index) + ".vs" + suffix));
                desc.pixel = binary(path.parent_path() / (std::to_string(index) + ".ps" + suffix));
                desc.constants = 240;
                desc.depthTest = desc.depthWrite = false;
                desc.colors = {format(fmt)};
                desc.blend = p.blend;
                desc.blending = {BlendFactor(src), BlendFactor(dst), BlendFactor(src), BlendFactor(dst)};
                desc.name = "MME " + p.name;
                bool end = false;
                std::set<uint32_t> slots;
                while (f >> token)
                {
                    if (token == "end")
                    {
                        end = true;
                        break;
                    }
                    check(token == "bind", "unexpected pass token");
                    uint32_t slot;
                    std::string name;
                    f >> slot >> std::quoted(name);
                    check(slot < 8 && slots.insert(slot).second, "invalid texture slot");
                    p.reads.emplace_back(slot, name);
                    desc.bindings.push_back({slot, BindingType::Texture});
                }
                check(end, "unterminated pass");
                desc.bindings.push_back({8, BindingType::Sampler, {filter, address, mipmaps}});
                if (object)
                {
                    desc.depth = Format::Depth32;
                    desc.depthTest = true;
                    desc.stride = sizeof(Vertex);
                    desc.attributes = {{"POSITION", 0, 0, offsetof(Vertex, position), VertexFormat::Float3},
                                       {"NORMAL", 0, 1, offsetof(Vertex, normal), VertexFormat::Float3},
                                       {"TEXCOORD", 0, 2, offsetof(Vertex, uv), VertexFormat::Float2}};
                    for (int alpha = 0; alpha < 2; ++alpha)
                        for (int both = 0; both < 2; ++both)
                        {
                            desc.depthWrite = !alpha;
                            desc.cull = both ? Cull::None : Cull::Back;
                            p.variants[alpha][both] = d.createPipeline(desc);
                        }
                }
                else
                    p.pipeline = d.createPipeline(desc);
                passes.push_back(std::move(p));
            }
            else if (token == "done")
            {
                done = true;
                break;
            }
            else
                check(false, "unknown package token " + token);
            check(bool(f), "truncated package");
        }
        check(done && !passes.empty() &&
                  (object ? passes.back().target == "$object" : sceneCount == 1 && passes.back().target == "$output"),
              "incomplete effect graph");
        std::set<std::string> known;
        for (auto &t : targets)
            if (t.format == "scene" || object)
                known.insert(t.name);
        if (object)
            known.insert("$object");
        for (auto &p : passes)
        {
            for (auto &[slot, name] : p.reads)
                check(name != p.target && known.contains(name), "read-before-write or feedback: " + name);
            check(p.target == "$output" || object && p.target == "$object" ||
                      std::any_of(targets.begin(), targets.end(),
                                  [&](auto &t) { return t.name == p.target && t.format != "scene"; }),
                  "unknown target");
            check(!p.blend || p.clear || known.contains(p.target), "blending into undefined target");
            known.insert(p.target);
        }
    }
    Texture texture(const std::string &name)
    {
        if (name == "$output")
            return output;
        for (auto &t : targets)
            if (t.name == name)
                return t.texture;
        throw std::runtime_error("MME: unknown texture " + name);
    }
    void resize(Texture source, uint32_t w, uint32_t h)
    {
        if (source == input && w == width && h == height)
            return;
        check(w && h && w <= 8192 && h <= 8192, "invalid viewport size");
        uint64_t totalBytes = uint64_t(w) * h * 4;
        for (auto &t : targets)
            if (t.format != "scene")
            {
                uint64_t tw = std::max(1u, uint32_t(w * t.x)), th = std::max(1u, uint32_t(h * t.y));
                check(tw <= 8192 && th <= 8192, "effect target exceeds 8192 pixels");
                totalBytes += tw * th * (t.format == "rgba32" ? 16 : t.format == "rgba16" ? 8 : 4);
            }
        check(totalBytes <= 512ull * 1024 * 1024, "effect targets exceed 512 MiB budget");
        d.graphicsQueue().waitIdle();
        releaseTargets();
        input = source;
        width = w;
        height = h;
        auto usage = TextureUsage::Color | TextureUsage::Sampled | TextureUsage::CopySource;
        output = d.createTexture({w, h, 1, 1, Format::RGBA8, usage, "MME output"});
        for (auto &t : targets)
            t.texture = t.format == "scene"
                            ? source
                            : d.createTexture({std::max(1u, uint32_t(w * t.x)), std::max(1u, uint32_t(h * t.y)), 1, 1,
                                               format(t.format), usage, "MME " + t.name});
        for (auto &p : passes)
        {
            std::vector<Binding> bindings;
            for (auto &[slot, name] : p.reads)
                bindings.push_back({slot, texture(name)});
            p.group = d.createBindings(p.pipeline, bindings);
        }
    }
};
Effect::Effect(RenderDevice &d, const std::string &package) : impl(std::make_unique<Impl>(d))
{
    std::filesystem::path temporary;
    auto compiled = compileSource(std::filesystem::u8path(package), temporary);
    auto utf8 = compiled.u8string();
    impl->load(std::string(reinterpret_cast<const char *>(utf8.data()), utf8.size()));
    if (!temporary.empty())
    {
        check(std::filesystem::weakly_canonical(temporary).parent_path() ==
                      std::filesystem::weakly_canonical(std::filesystem::temp_directory_path()) &&
                  temporary.filename().string().rfind("RME_MME_", 0) == 0,
              "unexpected compiler temporary directory");
        std::error_code error;
        std::filesystem::remove_all(temporary, error);
    }
}
Effect::~Effect() = default;
void Effect::setParameter(const std::string &name, std::span<const float> values)
{
    for (auto &p : impl->parameters)
        if (p.name == name)
        {
            check(values.size() == p.count, "wrong parameter width for " + name);
            for (auto x : values)
                check(std::isfinite(x), "nonfinite parameter override");
            std::copy(values.begin(), values.end(), p.value.begin());
            p.overridden = true;
            return;
        }
    throw std::invalid_argument("MME: unknown parameter " + name);
}
Effect::Output Effect::addPasses(FrameGraph &g, FrameGraph::Resource sourceResource, Texture source, uint32_t w,
                                 uint32_t h, float time, float elapsed)
{
    check(!impl->object, "object effect cannot run as postprocess");
    check(std::isfinite(time) && std::isfinite(elapsed), "nonfinite time");
    impl->resize(source, w, h);
    std::map<std::string, FrameGraph::Resource> resources;
    for (auto &t : impl->targets)
        resources[t.name] = t.format == "scene" ? sourceResource : g.importTexture("MME " + t.name, t.texture);
    auto result = g.importTexture("MME output", impl->output);
    resources["$output"] = result;
    std::array<std::array<float, 4>, 15> constants{};
    for (size_t i = 0; i < impl->parameters.size(); ++i)
    {
        auto &p = impl->parameters[i];
        constants[i] = p.value;
        if (!p.overridden)
        {
            if (p.semantic == "TIME")
                constants[i][0] = time;
            else if (p.semantic == "ELAPSEDTIME")
                constants[i][0] = elapsed;
            else if (p.semantic == "VIEWPORTPIXELSIZE")
                constants[i] = {float(w), float(h), 0, 0};
        }
    }
    for (auto &p : impl->passes)
    {
        std::vector<FrameGraph::Use> uses;
        std::set<FrameGraph::Resource> read;
        for (auto &[slot, name] : p.reads)
            if (read.insert(resources.at(name)).second)
                uses.push_back(FrameGraph::read(resources.at(name)));
        uses.push_back(FrameGraph::write(resources.at(p.target)));
        auto target = impl->texture(p.target);
        auto pipeline = p.pipeline;
        auto group = p.group;
        auto color = p.color;
        bool clear = p.clear;
        g.addPass("MME " + p.name, std::move(uses),
                  [target, pipeline, group, color, clear, constants](CommandList &base) {
                      auto &c = static_cast<GraphicsCommandList &>(base);
                      Rendering r;
                      ColorAttachment a{target};
                      a.clearEnabled = clear;
                      std::copy(color.begin(), color.end(), a.clear);
                      r.colors = {a};
                      c.beginRendering(r);
                      c.setPipeline(pipeline);
                      c.setBindings(group);
                      c.setConstants(bytes(constants));
                      c.draw(3);
                      c.endRendering();
                  });
    }
    return {result, impl->output};
}
bool Effect::objectEffect() const
{
    return impl->object;
}
void Effect::drawObject(GraphicsCommandList &c, const Surface &surface, const Material &material, Texture atlas,
                        Texture toon, Texture sphere, const float *vp, Vec3 eye, float time)
{
    check(impl->object, "postprocess effect cannot override object materials");
    std::array<std::array<float, 4>, 15> constants{};
    for (size_t i = 0; i < impl->parameters.size(); ++i)
    {
        auto &p = impl->parameters[i];
        auto &value = constants[i];
        value = p.value;
        if (p.overridden)
            continue;
        auto semantic = p.semantic;
        if (semantic.rfind("WORLDVIEWPROJECTION_", 0) == 0)
        {
            int row = semantic.back() - '0';
            check(row >= 0 && row < 4, "invalid matrix row");
            std::copy(vp + row * 4, vp + row * 4 + 4, value.begin());
        }
        else if (semantic.rfind("WORLD_", 0) == 0 || semantic.rfind("WORLDINVERSETRANSPOSE_", 0) == 0)
        {
            int row = semantic.back() - '0';
            check(row >= 0 && row < 4, "invalid world matrix row");
            value = {};
            value[row] = 1;
        }
        else if (semantic == "DIFFUSE_GEOMETRY")
            value = material.diffuse;
        else if (semantic == "AMBIENT_GEOMETRY")
            value = material.ambient;
        else if (semantic == "SPECULAR_GEOMETRY")
            value = material.specular;
        else if (semantic == "SPECULARPOWER")
            value[0] = material.specular[3];
        else if (semantic == "DIRECTION_LIGHT")
            value = {-.366f, -.680f, -.732f, 0};
        else if (semantic == "DIFFUSE_LIGHT")
            value = {1, 1, 1, 1};
        else if (semantic == "AMBIENT_LIGHT")
            value = {.2f, .2f, .2f, 1};
        else if (semantic == "SPECULAR_LIGHT")
            value = {1, 1, 1, 1};
        else if (semantic == "POSITION_CAMERA")
            value = {eye.x, eye.y, eye.z, 1};
        else if (semantic == "MATERIALTEXTURE")
            value[0] = !material.texture.empty();
        else if (semantic == "TOONTEXTURE")
            value[0] = !material.toon.empty();
        else if (semantic == "SPHEREMAP")
            value[0] = material.sphereMode;
        else if (semantic == "TIME")
            value[0] = time;
        else if (semantic == "VIEWPORTPIXELSIZE" || semantic == "ELAPSEDTIME")
            check(false, "object effect requires unsupported per-frame semantic " + semantic);
        else
            check(semantic.empty(), "unsupported object semantic " + semantic);
    }
    for (auto &pass : impl->passes)
    {
        auto pipeline = pass.variants[material.diffuse[3] < .999f][material.doubleSided];
        auto key = std::make_tuple(pipeline.value, atlas.value, toon.value, sphere.value);
        auto found = impl->objectGroups.find(key);
        if (found == impl->objectGroups.end())
        {
            std::vector<Binding> bindings;
            for (auto &[slot, name] : pass.reads)
            {
                auto t =
                    std::find_if(impl->targets.begin(), impl->targets.end(), [&](auto &t) { return t.name == name; });
                check(t != impl->targets.end(), "missing object texture");
                bindings.push_back({slot, t->format == "material" ? atlas : t->format == "toon" ? toon : sphere});
            }
            found = impl->objectGroups.emplace(key, impl->d.createBindings(pipeline, bindings)).first;
        }
        c.setPipeline(pipeline);
        c.setBindings(found->second);
        c.setConstants(bytes(constants));
        c.drawIndexed(surface.indexCount, 1, surface.firstIndex);
    }
}

} // namespace rme::mmd
