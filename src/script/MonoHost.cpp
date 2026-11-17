#include "rme/script/MonoHost.hpp"
#include "rme/animation/RigModules.hpp"
#include "rme/mmd/MmdModel.hpp"
#include <cmath>
#include <filesystem>
#include <map>
#include <mono/jit/jit.h>
#include <mono/metadata/appdomain.h>
#include <mono/metadata/assembly.h>
#include <mono/metadata/loader.h>
#include <mono/metadata/mono-config.h>
#include <mono/metadata/object.h>
#include <stdexcept>
#include <thread>
namespace rme::script
{
namespace
{
struct Context
{
    mmd::Model *model = nullptr;
    animation::ModularRig *rig = nullptr;
    std::string *log = nullptr;
    std::map<int, std::array<float, 4>> bones;
    std::map<int, float> morphs;
};
thread_local Context *active = nullptr;
int boneCount()
{
    return active ? (active->model ? int(active->model->statistics().bones) : int(active->rig->size())) : 0;
}
int morphCount()
{
    return active && active->model ? int(active->model->statistics().morphs) : 0;
}
int findBone(MonoString *text)
{
    if (!active || !text)
        return -1;
    char *name = mono_string_to_utf8(text);
    int i = active->model ? active->model->findBone(name) : active->rig->find(name);
    mono_free(name);
    return i;
}
int findMorph(MonoString *text)
{
    if (!active || !active->model || !text)
        return -1;
    char *name = mono_string_to_utf8(text);
    int i = active->model->findMorph(name);
    mono_free(name);
    return i;
}
MonoString *boneName(int i)
{
    if (!active || i < 0 || i >= boneCount())
        return nullptr;
    auto name = active->model ? active->model->boneNames()[i] : active->rig->joints()[i].name;
    return mono_string_new(mono_domain_get(), name.c_str());
}
MonoString *morphName(int i)
{
    if (!active || !active->model || i < 0 || i >= morphCount())
        return nullptr;
    auto name = active->model->morphNames()[i];
    return mono_string_new(mono_domain_get(), name.c_str());
}
void logMessage(MonoString *text)
{
    if (!active || !active->log || !text)
        return;
    char *msg = mono_string_to_utf8(text);
    try
    {
        if (active->log->size() < 65536)
        {
            active->log->append(msg);
            active->log->push_back('\n');
        }
    }
    catch (...)
    {
    }
    mono_free(msg);
}
int setBone(int i, float x, float y, float z, float w)
{
    if (!active || i < 0 || i >= boneCount())
        return 0;
    std::array<float, 4> q{x, y, z, w};
    double n = 0;
    for (float v : q)
    {
        if (!std::isfinite(v))
            return 0;
        n += double(v) * v;
    }
    if (n < 1e-12)
        return 0;
    for (auto &v : q)
        v = float(v / std::sqrt(n));
    try
    {
        active->bones[i] = q;
    }
    catch (...)
    {
        return 0;
    }
    return 1;
}
int setMorph(int i, float v)
{
    if (!active || i < 0 || i >= morphCount() || !std::isfinite(v) || v < 0 || v > 1)
        return 0;
    try
    {
        active->morphs[i] = v;
    }
    catch (...)
    {
        return 0;
    }
    return 1;
}
struct Runtime
{
    MonoDomain *domain = nullptr;
    std::thread::id owner = std::this_thread::get_id();
    Runtime()
    {
        mono_set_dirs(RME_MONO_ROOT "/lib", RME_MONO_ROOT "/etc");
        mono_config_parse(nullptr);
        domain = mono_jit_init_version("RME", "v4.0.30319");
        if (!domain)
            throw std::runtime_error("Mono initialization failed");
        mono_add_internal_call("Rme.Native::BoneCount", reinterpret_cast<const void *>(boneCount));
        mono_add_internal_call("Rme.Native::MorphCount", reinterpret_cast<const void *>(morphCount));
        mono_add_internal_call("Rme.Native::FindBone", reinterpret_cast<const void *>(findBone));
        mono_add_internal_call("Rme.Native::FindMorph", reinterpret_cast<const void *>(findMorph));
        mono_add_internal_call("Rme.Native::BoneName", reinterpret_cast<const void *>(boneName));
        mono_add_internal_call("Rme.Native::MorphName", reinterpret_cast<const void *>(morphName));
        mono_add_internal_call("Rme.Native::Log", reinterpret_cast<const void *>(logMessage));
        mono_add_internal_call("Rme.Native::TrySetBoneRotation", reinterpret_cast<const void *>(setBone));
        mono_add_internal_call("Rme.Native::TrySetMorph", reinterpret_cast<const void *>(setMorph));
    }
    ~Runtime()
    {
        if (domain)
            mono_jit_cleanup(domain);
    }
};
Runtime &runtime()
{
    static Runtime r;
    if (r.owner != std::this_thread::get_id())
        throw std::logic_error("Mono host must stay on its owner thread");
    return r;
}
} // namespace
struct MonoHost::Impl
{
    mmd::Model *model = nullptr;
    animation::ModularRig *rig = nullptr;
    MonoMethod *update = nullptr;
    MonoDomain *domain = nullptr;
    std::map<uint32_t, std::optional<std::array<float, 4>>> previousBones;
    std::map<uint32_t, std::optional<float>> previousMorphs;
    std::string log;
    ~Impl()
    {
        if (domain)
        {
            auto &rt = runtime();
            mono_domain_set(rt.domain, true);
            mono_domain_unload(domain);
        }
    }
};
MonoHost::MonoHost(mmd::Model &model, const std::string &assembly, const std::string &name)
    : impl(std::make_unique<Impl>())
{
    impl->model = &model;
    load(assembly, name);
}
MonoHost::MonoHost(animation::ModularRig &rig, const std::string &assembly, const std::string &name)
    : impl(std::make_unique<Impl>())
{
    impl->rig = &rig;
    load(assembly, name);
}
void MonoHost::load(const std::string &assembly, const std::string &name)
{
    auto &rt = runtime();
    std::string label = "RME script";
    impl->domain = mono_domain_create_appdomain(label.data(), nullptr);
    if (!impl->domain)
        throw std::runtime_error("cannot create Mono script domain");
    auto base = std::filesystem::u8path(assembly).parent_path().u8string();
    // Mono 6.12 dereferences config_file_name while creating a managed string.
    // A non-null config path is required even when no configuration file exists.
    auto config = assembly + ".config";
    mono_domain_set_config(impl->domain, reinterpret_cast<const char *>(base.c_str()), config.c_str());
    mono_domain_set(impl->domain, true);
    struct Restore
    {
        MonoDomain *root;
        ~Restore()
        {
            mono_domain_set(root, true);
        }
    } restore{rt.domain};
    auto a = mono_domain_assembly_open(impl->domain, assembly.c_str());
    if (!a)
        throw std::runtime_error("cannot open C# assembly: " + assembly);
    auto klass = mono_class_from_name(mono_assembly_get_image(a), "Rme", name.c_str());
    auto method = klass ? mono_class_get_method_from_name(klass, "Update", 2) : nullptr;
    if (!method)
        throw std::runtime_error("missing Rme." + name + ".Update(float,float)");
    // Contract is static void Update(float,float); reject a mismatched entry before invoking.
    auto sig = mono_method_signature(method);
    uint32_t iteratorIndex = 0;
    void *iter = nullptr;
    if (!(mono_method_get_flags(method, nullptr) & 0x10) ||
        mono_type_get_type(mono_signature_get_return_type(sig)) != MONO_TYPE_VOID)
        throw std::runtime_error("script entry must be static void");
    while (auto p = mono_signature_get_params(sig, &iter))
    {
        if (mono_type_is_byref(p) || mono_type_get_type(p) != MONO_TYPE_R4)
            throw std::runtime_error("script arguments must be float");
        ++iteratorIndex;
    }
    if (iteratorIndex != 2)
        throw std::runtime_error("script requires two float arguments");
    impl->update = method;
}
MonoHost::~MonoHost() = default;
void MonoHost::update(float time, float dt)
{
    runtime();
    if (active)
        throw std::logic_error("nested Mono updates are forbidden");
    if (!std::isfinite(time) || !std::isfinite(dt) || dt < 0 || dt > .1f)
        throw std::invalid_argument("invalid script time");
    auto &rt = runtime();
    mono_domain_set(impl->domain, true);
    struct Restore
    {
        MonoDomain *root;
        ~Restore()
        {
            mono_domain_set(root, true);
        }
    } restore{rt.domain};
    Context context{impl->model, impl->rig, &impl->log};
    active = &context;
    struct Reset
    {
        ~Reset()
        {
            active = nullptr;
        }
    } reset;
    void *args[]{&time, &dt};
    MonoObject *error = nullptr;
    mono_runtime_invoke(impl->update, nullptr, args, &error);
    if (error)
    {
        std::string message = std::string("C# Update failed: ") + mono_class_get_name(mono_object_get_class(error));
        MonoObject *nested = nullptr;
        auto text = mono_object_to_string(error, &nested);
        if (text && !nested)
        {
            char *utf8 = mono_string_to_utf8(text);
            message = utf8;
            mono_free(utf8);
        }
        throw std::runtime_error(message);
    }
    for (auto &[i, q] : context.bones)
        if (impl->model)
        {
            if (!impl->previousBones.contains(i))
                impl->previousBones.emplace(i, impl->model->boneRotationOverride(i));
            impl->model->setBoneRotation(i, q);
        }
        else
            impl->rig->setRotation(i, q);
    for (auto &[i, v] : context.morphs)
    {
        if (!impl->previousMorphs.contains(i))
            impl->previousMorphs.emplace(i, impl->model->morphOverride(i));
        impl->model->setMorph(i, v);
    }
}
void MonoHost::clearEdits()
{
    runtime();
    if (!impl->model)
        return;
    for (auto &[i, q] : impl->previousBones)
    {
        if (q)
            impl->model->setBoneRotation(i, *q);
        else
            impl->model->clearBoneRotation(i);
    }
    for (auto &[i, v] : impl->previousMorphs)
    {
        if (v)
            impl->model->setMorph(i, *v);
        else
            impl->model->clearMorph(i);
    }
    impl->previousBones.clear();
    impl->previousMorphs.clear();
}
std::string MonoHost::takeLog()
{
    auto text = std::move(impl->log);
    impl->log.clear();
    return text;
}
} // namespace rme::script
