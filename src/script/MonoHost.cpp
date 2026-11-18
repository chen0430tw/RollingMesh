#include "rme/script/MonoHost.hpp"
#include "rme/script/GameplayApi.hpp"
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
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <iostream>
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
    GameplayApi* gameplay=nullptr;
    std::vector<uint64_t> ids;
    std::vector<SceneCommand> commands;
    std::vector<SoundRequest> sounds;
};
thread_local Context *active = nullptr;
int boneCount()
{
    return active ? (active->model ? int(active->model->statistics().bones) : active->rig?int(active->rig->size()):0) : 0;
}
int morphCount()
{
    return active && active->model ? int(active->model->statistics().morphs) : 0;
}
int findBone(MonoString *text)
{
    if (!active || !text || (!active->model&&!active->rig))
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
int sceneSound(MonoString*name,float x,float y,float z,float volume){try{
    if(!active||!active->gameplay||!active->gameplay->playSound||!name||mono_string_length(name)<1||mono_string_length(name)>32767||active->sounds.size()>=64||!std::isfinite(volume)||volume<0||volume>1||!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(z)||std::abs(x)>=1e6f||std::abs(y)>=1e6f||std::abs(z)>=1e6f)return 0;
    auto chars=mono_string_chars(name);for(int i=0;i<mono_string_length(name);++i)if(!chars[i])return 0;
    std::unique_ptr<char,decltype(&mono_free)> raw(mono_string_to_utf8(name),mono_free);if(!raw)return 0;std::string path=raw.get();if(path.size()>32767)return 0;
    active->sounds.push_back({std::move(path),{x,y,z},volume});return 1;
}catch(...){return 0;}}
int sceneObjectCount(){return active?int(active->ids.size()):0;}
uint64_t sceneObjectAt(int index){return active&&index>=0&&size_t(index)<active->ids.size()?active->ids[index]:0;}
int scenePosition(uint64_t id,float*x,float*y,float*z){try{if(!active||!active->gameplay||!active->gameplay->position||!x||!y||!z)return 0;auto p=active->gameplay->position(id);if(!p)return 0;*x=p->x;*y=p->y;*z=p->z;return 1;}catch(...){return 0;}}
int sceneSetPosition(uint64_t id,float x,float y,float z){try{if(!active||!active->gameplay||!active->gameplay->apply||!active->gameplay->position||!active->gameplay->position(id)||active->commands.size()>=4096||!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(z)||std::abs(x)>=1e6f||std::abs(y)>=1e6f||std::abs(z)>=1e6f)return 0;active->commands.push_back({SceneCommand::Kind::Position,id,{x,y,z}});return 1;}catch(...){return 0;}}
int sceneDestroy(uint64_t id){try{if(!active||!active->gameplay||!active->gameplay->apply||!active->gameplay->position||!active->gameplay->position(id)||active->commands.size()>=4096)return 0;active->commands.push_back({SceneCommand::Kind::Destroy,id});return 1;}catch(...){return 0;}}
float sceneAction(int index){return active&&active->gameplay&&index>=0&&index<int(Key::Count)?active->gameplay->input.value(Key(index)):0;}
int sceneRaycast(float ax,float ay,float az,float bx,float by,float bz,uint64_t*id,float*fraction){try{if(!active||!active->gameplay||!active->gameplay->raycast||!id||!fraction)return 0;auto hit=active->gameplay->raycast({ax,ay,az},{bx,by,bz});if(!hit)return 0;*id=hit->id;*fraction=hit->fraction;return 1;}catch(...){return 0;}}
struct Runtime
{
    MonoDomain *domain = nullptr;
    std::thread::id owner = std::this_thread::get_id();
    Runtime()
    {
        auto root=std::filesystem::path(RME_MONO_ROOT);wchar_t executable[32768]{};auto length=GetModuleFileNameW(nullptr,executable,32768);
        if(!length||length>=32768)throw std::runtime_error("cannot locate Mono host executable");
        auto folder=std::filesystem::path(executable).parent_path();auto bundled=folder/L"mono";
        if(std::filesystem::is_directory(bundled/L"lib/mono/4.5"))root=bundled;
        else if(std::filesystem::is_regular_file(folder/L"manifest.json"))throw std::runtime_error("packaged gameplay script requires the bundled Mono framework");
        auto toUtf8=[](const std::filesystem::path&p){auto value=p.generic_u8string();return std::string(reinterpret_cast<const char*>(value.data()),value.size());};
        auto lib=toUtf8(root/L"lib"),etc=toUtf8(root/L"etc");mono_set_dirs(lib.c_str(),etc.c_str());std::cout<<"[mono] runtime_root="<<toUtf8(root)<<std::endl;
        mono_config_parse(nullptr);
        domain = mono_jit_init_version("RME", "v4.0.30319");
        if (!domain)
            throw std::runtime_error("Mono initialization failed");
        mono_add_internal_call("Rme.SceneNative::RequestSound",reinterpret_cast<const void*>(sceneSound));
        mono_add_internal_call("Rme.SceneNative::ObjectCount",reinterpret_cast<const void*>(sceneObjectCount));
        mono_add_internal_call("Rme.SceneNative::ObjectAt",reinterpret_cast<const void*>(sceneObjectAt));
        mono_add_internal_call("Rme.SceneNative::TryGetPosition",reinterpret_cast<const void*>(scenePosition));
        mono_add_internal_call("Rme.SceneNative::TrySetPosition",reinterpret_cast<const void*>(sceneSetPosition));
        mono_add_internal_call("Rme.SceneNative::TryDestroy",reinterpret_cast<const void*>(sceneDestroy));
        mono_add_internal_call("Rme.SceneNative::ActionValue",reinterpret_cast<const void*>(sceneAction));
        mono_add_internal_call("Rme.SceneNative::Raycast",reinterpret_cast<const void*>(sceneRaycast));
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
    GameplayApi* gameplay=nullptr;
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
MonoHost::MonoHost(GameplayApi&api,const std::string&assembly,const std::string&name):impl(std::make_unique<Impl>()){impl->gameplay=&api;load(assembly,name);}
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
    context.gameplay=impl->gameplay;if(context.gameplay&&context.gameplay->objects)context.ids=context.gameplay->objects();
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
    if(context.gameplay&&context.gameplay->apply&&!context.commands.empty())context.gameplay->apply(context.commands);
    if(context.gameplay&&context.gameplay->playSound)for(auto&request:context.sounds){bool played=false;try{played=context.gameplay->playSound(request);}catch(...){}if(!played&&impl->log.size()<65536)impl->log+="Audio request could not be played: "+request.path+"\n";}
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
