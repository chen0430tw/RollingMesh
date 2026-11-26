#pragma once
#include <array>
#include <memory>
#include <string>
#include <vector>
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
// A mesh handed over by an importer plugin.
struct ImportedMesh {
    std::string name;
    std::vector<float> positions;
    std::vector<int> triangles;
    std::array<float, 4> color{1, 1, 1, 1};
    std::vector<float> normals, uvs; // optional, per vertex
    std::string texture;
};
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
    // Importer plugin: Rme.Importer.Extensions() and Rme.Importer.Import(string).
    explicit MonoHost(const std::string &importerAssembly);
    std::string extensions();
    // output: a folder the plugin may write generated files into (Editor.OutputFolder()).
    std::vector<ImportedMesh> import(const std::string &path, const std::string &output = {});
    // Compiles one C# file against the engine API; throws with the compiler output.
    static std::string compile(const std::string &source, const std::string &folder);
    ~MonoHost();
    MonoHost(const MonoHost &) = delete;
    MonoHost &operator=(const MonoHost &) = delete;
    // Native edits are staged, validated, then committed only after Update succeeds.
    void update(float time, float dt);
    void clearEdits();
    std::string takeLog();
};
} // namespace rme::script
