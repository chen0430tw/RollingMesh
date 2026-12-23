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
    // tools: put the editor into the owner's menu bar and on F6; off in a finished game.
    ScriptEditor(void *owner, mmd::Model *target, bool show = false, bool tools = true);
    ~ScriptEditor();
    bool message(void *nativeMsg);
    void update(float dt);
    // Focus a recoverable initial file; loading does not automatically execute it.
    void show(bool visible);
    void open(const std::string &path);
    void loadAssembly(const std::string &path);
};
} // namespace rme::script
