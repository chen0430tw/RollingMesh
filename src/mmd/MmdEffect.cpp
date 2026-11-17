#define NOMINMAX
#include "rme/mmd/MmdEffect.hpp"
#include "rme/mmd/MmdRenderer.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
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
    unsigned packageVersion = 1;
    std::shared_ptr<ControlObjects> controls;
    std::string self, owner, defaultOwner;
    std::vector<Effect::Object> scene;
    std::array<float, 16> sceneVP{};
    Vec3 sceneEye{};
    Address address = Address::Clamp;
    Filter filter = Filter::Linear;
    bool mipmaps = true;
    std::map<std::tuple<uint64_t, uint64_t, uint64_t, uint64_t>, BindingGroup> objectGroups;
    struct Parameter
    {
        std::string name, semantic;
        uint32_t count = 0;
        std::array<float, 4> value{};
        bool overridden = false, warned = false;
        std::string controlObject, controlItem, controlKind;
        int controlRow = -1;
    };
    struct Rule
    {
        std::string pattern;
        std::unique_ptr<Effect> effect;
        bool hide = false;
    };
    struct Target
    {
        std::string name, format;
        float x = 1, y = 1;
        Texture texture{}, depth{};
        bool offscreen = false;
        float clearDepth = 1;
        std::array<float, 4> clear{};
        std::vector<Rule> mappings;
    };
    struct Pass
    {
        std::string name, target;
        std::vector<std::string> writes;
        std::vector<Format> formats;
        PipelineDesc description;
        std::map<std::vector<Format>, std::array<Pipeline, 4>> extraVariants;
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
            if (t.texture && t.format != "scene" && !object)
                d.destroy(t.texture);
            t.texture = {};
            if (t.depth)
                d.destroy(t.depth);
            t.depth = {};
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
            for (auto &[key, row] : p.extraVariants)
                for (auto pipeline : row)
                    if (pipeline)
                        d.destroy(pipeline);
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
        check((object || token == "RME_MME") && (version == 1 || version == 2), "unsupported package version");
        packageVersion = version;
        size_t sceneCount = 0;
        bool done = false;
        while (f >> token)
        {
            if (token == "owner")
            {
                f >> std::quoted(defaultOwner);
            }
            else if (token == "sampler")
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
                          p.semantic == "VIEWPORTPIXELSIZE" || p.semantic == "CONTROLOBJECT" || object,
                      "unsupported parameter semantic");
                for (float v : p.value)
                    check(std::isfinite(v), "nonfinite parameter");
                parameters.push_back(p);
            }
            else if (token == "control")
            {
                size_t index;
                f >> index;
                check(index < parameters.size(), "invalid control index");
                auto &p = parameters[index];
                f >> std::quoted(p.controlObject) >> std::quoted(p.controlItem) >> std::quoted(p.controlKind) >>
                    p.controlRow;
                check(p.semantic == "CONTROLOBJECT" && !p.controlObject.empty() &&
                          (p.controlKind == "bool" || p.controlKind == "float" || p.controlKind == "float3" ||
                           p.controlKind == "float4" || p.controlKind == "matrix"),
                      "invalid controller binding");
                check(p.controlKind == "matrix" ? p.controlRow >= 0 && p.controlRow < 4 : p.controlRow == -1,
                      "invalid controller row");
            }
            else if (token == "texture")
            {
                Target t;
                f >> std::quoted(t.name) >> std::quoted(t.format) >> t.x >> t.y;
                check(targets.size() < 32 &&
                          std::none_of(targets.begin(), targets.end(), [&](auto &v) { return v.name == t.name; }),
                      "duplicate/too many textures");
                check(std::isfinite(t.x) && std::isfinite(t.y) && t.x > 0 && t.y > 0 && t.x <= 4 && t.y <= 4,
                      "invalid target ratio");
                if (t.format == "scene")
                    ++sceneCount;
                else if (object)
                    check(t.format == "material" || t.format == "toon" || t.format == "sphere" || t.format == "shared",
                          "invalid material texture semantic");
                else
                    format(t.format);
                targets.push_back(std::move(t));
            }
            else if (token == "offscreen")
            {
                std::string name;
                f >> std::quoted(name);
                auto t = std::find_if(targets.begin(), targets.end(), [&](auto &t) { return t.name == name; });
                check(t != targets.end() && !object && t->format != "scene", "invalid offscreen target");
                t->offscreen = true;
                f >> t->clearDepth;
                for (auto &x : t->clear)
                    f >> x;
                check(t->clearDepth >= 0 && t->clearDepth <= 1, "invalid offscreen depth");
            }
            else if (token == "mapping")
            {
                std::string name, pattern, child;
                f >> std::quoted(name) >> std::quoted(pattern) >> std::quoted(child);
                auto t = std::find_if(targets.begin(), targets.end(), [&](auto &t) { return t.name == name; });
                check(t != targets.end() && t->offscreen, "mapping target missing");
                Rule rule;
                rule.pattern = pattern;
                rule.hide = child == "hide";
                if (!rule.hide)
                {
                    auto rel = std::filesystem::u8path(child);
                    check(!rel.is_absolute() && child.find("..") == std::string::npos, "invalid child package path");
                    auto childPath = path.parent_path() / rel;
                    auto u = childPath.u8string();
                    rule.effect =
                        std::make_unique<Effect>(d, std::string(reinterpret_cast<const char *>(u.data()), u.size()));
                    check(rule.effect->objectEffect(), "offscreen child must be object effect");
                }
                t->mappings.push_back(std::move(rule));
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
                p.formats = desc.colors;
                p.writes = {p.target};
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
                    if (token == "color")
                    {
                        uint32_t slot;
                        std::string name, colorFormat;
                        f >> slot >> std::quoted(name) >> std::quoted(colorFormat);
                        check(slot == p.writes.size() && slot < 4, "invalid MRT slot");
                        p.writes.push_back(name);
                        p.formats.push_back(format(colorFormat));
                        continue;
                    }
                    check(token == "bind", "unexpected pass token");
                    uint32_t slot;
                    std::string name;
                    f >> slot >> std::quoted(name);
                    check(slot < 32 && slots.insert(slot).second, "invalid texture slot");
                    p.reads.emplace_back(slot, name);
                    desc.bindings.push_back({slot, BindingType::Texture});
                }
                check(end, "unterminated pass");
                desc.colors = p.formats;
                desc.bindings.push_back(
                    {packageVersion == 1 ? 8u : 32u, BindingType::Sampler, {filter, address, mipmaps}});
                if (object)
                {
                    desc.depth = Format::Depth32;
                    desc.depthTest = true;
                    desc.stride = sizeof(Vertex);
                    desc.attributes = {{"POSITION", 0, 0, offsetof(Vertex, position), VertexFormat::Float3},
                                       {"NORMAL", 0, 1, offsetof(Vertex, normal), VertexFormat::Float3},
                                       {"TEXCOORD", 0, 2, offsetof(Vertex, uv), VertexFormat::Float2}};
                    p.description = desc;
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
            if (t.format == "scene" || t.offscreen || object)
                known.insert(t.name);
        for (auto &target : targets)
            if (target.offscreen)
                for (auto &rule : target.mappings)
                    if (rule.effect)
                        for (uint32_t i = 0; i < rule.effect->objectPassCount(); ++i)
                            for (auto &name : rule.effect->objectTargets(i))
                                if (name != "$object")
                                    known.insert(name);
        if (object)
            known.insert("$object");
        for (auto &p : passes)
        {
            for (auto &[slot, name] : p.reads)
                check(std::find(p.writes.begin(), p.writes.end(), name) == p.writes.end() && known.contains(name),
                      "read-before-write or feedback: " + name);
            check(p.target == "$output" || object && p.target == "$object" ||
                      std::any_of(targets.begin(), targets.end(),
                                  [&](auto &t) { return t.name == p.target && t.format != "scene"; }),
                  "unknown target");
            check(!p.blend || p.clear || known.contains(p.target), "blending into undefined target");
            known.insert(p.writes.begin(), p.writes.end());
        }
    }
    static bool glob(std::string pattern, std::string text)
    {
        auto lower = [](std::string &s) {
            for (auto &c : s)
                if (static_cast<unsigned char>(c) < 128)
                    c = char(std::tolower(static_cast<unsigned char>(c)));
        };
        lower(pattern);
        lower(text);
        size_t p = 0, t = 0, star = std::string::npos, retry = 0;
        while (t < text.size())
        {
            if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == text[t]))
            {
                ++p;
                ++t;
            }
            else if (p < pattern.size() && pattern[p] == '*')
            {
                star = p++;
                retry = t;
            }
            else if (star != std::string::npos)
            {
                p = star + 1;
                t = ++retry;
            }
            else
                return false;
        }
        while (p < pattern.size() && pattern[p] == '*')
            ++p;
        return p == pattern.size();
    }
    Target &target(const std::string &name)
    {
        auto t = std::find_if(targets.begin(), targets.end(), [&](auto &t) { return t.name == name; });
        check(t != targets.end(), "unknown offscreen/shared target " + name);
        return *t;
    }
    void addOffscreen(FrameGraph &graph, const std::map<std::string, FrameGraph::Resource> &resources)
    {
        struct Draw
        {
            Effect::Object object;
            Effect *effect = nullptr;
            uint32_t pass = 0;
        };
        struct Batch
        {
            std::vector<std::string> writes, reads;
            std::vector<Format> formats;
            std::vector<Draw> draws;
        };
        struct Plan
        {
            Target *primary = nullptr;
            std::vector<Batch> batches;
            std::set<std::string> reads, writes;
        };
        std::vector<Plan> plans;
        for (auto &t : targets)
            if (t.offscreen)
            {
                Plan plan;
                plan.primary = &t;
                for (auto &object : scene)
                {
                    if (!object.visible || !object.renderer)
                        continue;
                    if (controls)
                    {
                        auto visible = controls->resolve(object.name, "", "bool");
                        if (visible && !visible->empty() && !(*visible)[0])
                            continue;
                    }
                    Rule *selected = nullptr;
                    for (auto &rule : t.mappings)
                        if ((rule.pattern == "self" && object.name == self) || glob(rule.pattern, object.name))
                        {
                            selected = &rule;
                            break;
                        }
                    if (selected && selected->hide)
                        continue;
                    auto child = selected ? selected->effect.get() : nullptr;
                    uint32_t count = child ? child->objectPassCount() : 1;
                    for (uint32_t pass = 0; pass < count; ++pass)
                    {
                        Batch batch;
                        batch.writes = child ? child->objectTargets(pass) : std::vector<std::string>{"$object"};
                        batch.writes[0] = t.name;
                        for (auto &name : batch.writes)
                        {
                            auto &output = target(name);
                            check(output.format != "scene", "offscreen pass cannot overwrite scene capture");
                            check(std::max(1u, uint32_t(width * output.x)) == std::max(1u, uint32_t(width * t.x)) &&
                                      std::max(1u, uint32_t(height * output.y)) == std::max(1u, uint32_t(height * t.y)),
                                  "offscreen MRT extent mismatch");
                            batch.formats.push_back(format(output.format));
                            plan.writes.insert(name);
                        }
                        if (child)
                            for (auto &name : child->sharedReads(pass))
                            {
                                check(std::find(batch.writes.begin(), batch.writes.end(), name) == batch.writes.end(),
                                      "offscreen texture feedback " + name);
                                child->bindSharedTexture(name, texture(name));
                                batch.reads.push_back(name);
                                plan.reads.insert(name);
                            }
                        batch.draws.push_back({object, child, pass});
                        plan.batches.push_back(std::move(batch));
                    }
                }
                // Hidden/empty object sets still define a cleared texture and depth result.
                if (plan.batches.empty())
                {
                    for (auto &rule : t.mappings)
                        if (rule.effect)
                            for (uint32_t pass = 0; pass < rule.effect->objectPassCount(); ++pass)
                            {
                                Batch b;
                                b.writes = rule.effect->objectTargets(pass);
                                b.writes[0] = t.name;
                                for (auto &name : b.writes)
                                {
                                    b.formats.push_back(format(target(name).format));
                                    plan.writes.insert(name);
                                }
                                plan.batches.push_back(std::move(b));
                            }
                    if (plan.batches.empty())
                    {
                        Batch b;
                        b.writes = {t.name};
                        b.formats = {format(t.format)};
                        plan.writes.insert(t.name);
                        plan.batches.push_back(std::move(b));
                    }
                }
                plans.push_back(std::move(plan));
            }
        std::map<std::string, size_t> producers;
        for (size_t i = 0; i < plans.size(); ++i)
            for (auto &name : plans[i].writes)
                check(producers.emplace(name, i).second, "multiple offscreen producers for shared target " + name);
        std::set<std::string> initialized;
        for (auto &t : targets)
            if (t.format == "scene")
                initialized.insert(t.name);
        std::vector<bool> complete(plans.size());
        size_t remaining = plans.size();
        while (remaining)
        {
            bool progress = false;
            for (size_t i = 0; i < plans.size(); ++i)
            {
                if (complete[i])
                    continue;
                auto &plan = plans[i];
                bool ready = true;
                for (auto &name : plan.reads)
                {
                    auto source = producers.find(name);
                    if (source != producers.end() && source->second != i && !complete[source->second])
                        ready = false;
                    else if (source == producers.end())
                        check(initialized.contains(name), "offscreen reads target with no producer: " + name);
                }
                if (!ready)
                    continue;
                auto depthResource = graph.importTexture("MME depth " + plan.primary->name, plan.primary->depth);
                bool clearDepth = true;
                for (auto &batch : plan.batches)
                {
                    std::vector<FrameGraph::Use> uses;
                    for (auto &name : batch.reads)
                    {
                        check(initialized.contains(name), "offscreen reads before production: " + name);
                        uses.push_back(FrameGraph::read(resources.at(name)));
                    }
                    Rendering render;
                    for (auto &name : batch.writes)
                    {
                        auto &output = target(name);
                        ColorAttachment color{output.texture};
                        color.clearEnabled = !initialized.contains(name);
                        std::copy(output.clear.begin(), output.clear.end(), color.clear);
                        render.colors.push_back(color);
                        uses.push_back(FrameGraph::write(resources.at(name)));
                        initialized.insert(name);
                    }
                    render.depth = plan.primary->depth;
                    render.clearDepth = plan.primary->clearDepth;
                    render.clearDepthEnabled = clearDepth;
                    clearDepth = false;
                    uses.push_back(FrameGraph::write(depthResource, ResourceState::DepthWrite));
                    auto draws = batch.draws;
                    auto formats = batch.formats;
                    auto vp = sceneVP;
                    auto eye = sceneEye;
                    auto registry = controls;
                    auto owner = self;
                    graph.addPass("MME offscreen " + plan.primary->name, std::move(uses),
                                  [render, draws, formats, vp, eye, registry, owner](CommandList &base) {
                                      auto &c = static_cast<GraphicsCommandList &>(base);
                                      c.beginRendering(render);
                                      for (auto &draw : draws)
                                      {
                                          if (draw.effect)
                                              draw.effect->setControlObjects(registry, draw.object.name, owner);
                                          draw.object.renderer->drawGeometry(c, vp.data(), eye, draw.effect, formats,
                                                                             draw.pass);
                                      }
                                      c.endRendering();
                                  });
                }
                complete[i] = true;
                --remaining;
                progress = true;
            }
            check(progress, "cyclic offscreen dependencies");
        }
    }
    bool controlValue(Parameter &p, std::array<float, 4> &value)
    {
        if (p.semantic != "CONTROLOBJECT")
            return false;
        auto alias = p.controlObject;
        for (auto &c : alias)
            if (static_cast<unsigned char>(c) < 128)
                c = char(std::tolower(static_cast<unsigned char>(c)));
        auto name = alias == "(self)" ? self : alias == "(offscreenowner)" ? owner : p.controlObject;
        auto result =
            controls ? controls->resolve(name, p.controlItem, p.controlKind) : std::optional<std::vector<float>>{};
        if (!result)
        {
            if (!p.warned)
            {
                std::fprintf(stderr, "[MME] unresolved control %s:%s (parameter %s): using declared default\n",
                             name.c_str(), p.controlItem.c_str(), p.name.c_str());
                p.warned = true;
            }
            return true;
        }
        if (p.controlRow >= 0)
        {
            check(result->size() == 16, "controller matrix has wrong width");
            std::copy_n(result->begin() + p.controlRow * 4, 4, value.begin());
        }
        else
        {
            check(result->size() >= p.count, "controller value has wrong width");
            std::copy_n(result->begin(), p.count, value.begin());
        }
        return true;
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
        for (auto &t : targets)
            if (t.offscreen)
            {
                uint32_t tw = std::max(1u, uint32_t(w * t.x)), th = std::max(1u, uint32_t(h * t.y));
                t.depth = d.createTexture({tw, th, 1, 1, Format::Depth32, TextureUsage::Depth, "MME offscreen depth"});
            }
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
    impl->addOffscreen(g, resources);
    auto result = g.importTexture("MME output", impl->output);
    resources["$output"] = result;
    std::array<std::array<float, 4>, 15> constants{};
    for (size_t i = 0; i < impl->parameters.size(); ++i)
    {
        auto &p = impl->parameters[i];
        constants[i] = p.value;
        if (!p.overridden)
        {
            if (impl->controlValue(p, constants[i]))
                continue;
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
        std::vector<Texture> attachments;
        for (auto &name : p.writes)
        {
            uses.push_back(FrameGraph::write(resources.at(name)));
            attachments.push_back(impl->texture(name));
        }
        auto pipeline = p.pipeline;
        auto group = p.group;
        auto color = p.color;
        bool clear = p.clear;
        g.addPass("MME " + p.name, std::move(uses),
                  [attachments, pipeline, group, color, clear, constants](CommandList &base) {
                      auto &c = static_cast<GraphicsCommandList &>(base);
                      Rendering r;
                      for (auto target : attachments)
                      {
                          ColorAttachment a{target};
                          a.clearEnabled = clear;
                          std::copy(color.begin(), color.end(), a.clear);
                          r.colors.push_back(a);
                      }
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
                        Texture toon, Texture sphere, const float *vp, Vec3 eye, float time,
                        std::span<const Format> formats, uint32_t onlyPass)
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
        if (impl->controlValue(p, value))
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
        if (onlyPass != ~0u && size_t(&pass - impl->passes.data()) != onlyPass)
            continue;
        check(formats.empty() || formats.size() == pass.writes.size(), "object shader MRT output count mismatch");
        auto pipeline = pass.variants[material.diffuse[3] < .999f][material.doubleSided];
        if (!formats.empty() && !std::equal(formats.begin(), formats.end(), pass.formats.begin(), pass.formats.end()))
        {
            std::vector<Format> key(formats.begin(), formats.end());
            auto &variants = pass.extraVariants[key];
            auto i = (material.diffuse[3] < .999f ? 2 : 0) + (material.doubleSided ? 1 : 0);
            if (!variants[i])
            {
                auto desc = pass.description;
                desc.colors = key;
                desc.depthWrite = material.diffuse[3] >= .999f;
                desc.cull = material.doubleSided ? Cull::None : Cull::Back;
                variants[i] = impl->d.createPipeline(desc);
            }
            pipeline = variants[i];
        }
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
                auto view = t->format == "shared"     ? t->texture
                            : t->format == "material" ? atlas
                            : t->format == "toon"     ? toon
                                                      : sphere;
                check(bool(view), "unbound shared texture " + name);
                bindings.push_back({slot, view});
            }
            found = impl->objectGroups.emplace(key, impl->d.createBindings(pipeline, bindings)).first;
        }
        c.setPipeline(pipeline);
        c.setBindings(found->second);
        c.setConstants(bytes(constants));
        c.drawIndexed(surface.indexCount, 1, surface.firstIndex);
    }
}

void Effect::setControlObjects(std::shared_ptr<ControlObjects> values, std::string self, std::string owner)
{
    impl->controls = std::move(values);
    impl->self = self.empty() ? impl->defaultOwner : std::move(self);
    impl->owner = std::move(owner);
}
void Effect::setScene(std::span<const Object> objects, const float *vp, Vec3 eye)
{
    impl->scene.assign(objects.begin(), objects.end());
    std::copy_n(vp, 16, impl->sceneVP.begin());
    impl->sceneEye = eye;
}
uint32_t Effect::objectPassCount() const
{
    return uint32_t(impl->passes.size());
}
std::vector<std::string> Effect::objectTargets(uint32_t pass) const
{
    check(impl->object && pass < impl->passes.size(), "invalid object pass");
    return impl->passes[pass].writes;
}
std::vector<std::string> Effect::sharedReads(uint32_t pass) const
{
    check(impl->object && pass < impl->passes.size(), "invalid object pass");
    std::vector<std::string> names;
    for (auto &[slot, name] : impl->passes[pass].reads)
    {
        auto t = std::find_if(impl->targets.begin(), impl->targets.end(), [&](auto &t) { return t.name == name; });
        if (t != impl->targets.end() && t->format == "shared")
            names.push_back(name);
    }
    return names;
}
void Effect::bindSharedTexture(const std::string &name, Texture texture)
{
    check(impl->object, "shared binding requires object effect");
    for (auto &t : impl->targets)
        if (t.name == name && t.format == "shared")
        {
            if (t.texture != texture)
            {
                for (auto &[key, g] : impl->objectGroups)
                    impl->d.destroy(g);
                impl->objectGroups.clear();
                t.texture = texture;
            }
            return;
        }
    throw std::runtime_error("MME: unknown shared target " + name);
}
Texture Effect::namedTexture(const std::string &name) const
{
    return impl->texture(name);
}
} // namespace rme::mmd
