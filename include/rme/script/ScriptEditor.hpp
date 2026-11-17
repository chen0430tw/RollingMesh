#pragma once
#include <memory>
#include <string>
namespace rme::mmd
{
class Model;
}
namespace rme::script
{
class ScriptEditor
{
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    ScriptEditor(void *owner, mmd::Model *target, bool show = false);
    ~ScriptEditor();
    bool message(void *nativeMsg);
    void update(float dt);
    // Focus a recoverable initial file; loading does not automatically execute it.
    void show(bool visible);
    void open(const std::string &path);
    void loadAssembly(const std::string &path);
};
} // namespace rme::script
