#pragma once
#include <cstdint>
#include <memory>
#include <string>
namespace rme::mmd
{
class Model;
}
namespace rme::script
{
// UI-independent controller. Compile is asynchronous; Mono calls stay on the engine thread.
class ScriptSession
{
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    explicit ScriptSession(mmd::Model &);
    ~ScriptSession();
    bool compile(const std::string &source);
    void loadAssembly(const std::string &);
    void poll();
    void update(float dt);
    void togglePause();
    void stop();
    bool busy() const;
    bool running() const;
    bool paused() const;
    bool hasScript() const;
    uint64_t revision() const;
    uint64_t changed() const;
    const std::string &status() const;
    const std::string &diagnostics() const;
};
} // namespace rme::script
