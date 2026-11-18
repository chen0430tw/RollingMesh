#pragma once
#include <memory>
#include <string>
namespace rme::mmd
{
class Model;
}
namespace rme::animation
{
class ModularRig;
}
namespace rme::script
{
struct GameplayApi;
// Trusted local C# only: Mono is not a security sandbox. Call on the owning thread.
class MonoHost
{
    struct Impl;
    std::unique_ptr<Impl> impl;
    void load(const std::string &, const std::string &);

  public:
    MonoHost(mmd::Model &, const std::string &assembly, const std::string &className = "RigScript");
    MonoHost(animation::ModularRig &, const std::string &assembly, const std::string &className = "RigScript");
    MonoHost(GameplayApi &, const std::string &assembly, const std::string &className = "GameScript");
    ~MonoHost();
    MonoHost(const MonoHost &) = delete;
    MonoHost &operator=(const MonoHost &) = delete;
    // Native edits are staged, validated, then committed only after Update succeeds.
    void update(float time, float dt);
    void clearEdits();
    std::string takeLog();
};
} // namespace rme::script
