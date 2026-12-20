#pragma once
#include <array>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace rme::editor {
struct Asset {
  std::string name, source, kind, record;
};
struct Material {
  std::array<float, 4> color{1, 1, 1, 1};
  float metallic = 0, roughness = .6f;
  std::string texture;
  // RollingAnime 色指定 of this material: its own shadow colour, light / shadow border and
  // hard highlight, and its own ink colour for the lines around it. Off means the whole
  // project's 色指定 (the timeline's) decides, as it did before.
  bool toon = false;
  std::array<float, 3> shadow{.62f, .56f, .78f};
  float threshold = .05f, highlight = 0;
  bool inked = false;
  std::array<float, 3> ink{.02f, .015f, .025f};
  bool anime() const { return toon || inked; }
  void validate() const;
  bool operator==(const Material &) const = default;
};
Material readMaterial(const std::string &);
void saveMaterial(const std::string &, const Material &);
struct Key {
  double time = 0;
  unsigned bone = 0;
  std::array<float, 3> euler{};
};
struct Clip {
  double duration = 3;
  std::vector<Key> keys;
  void put(Key);
  void erase(double, unsigned);
  void validate() const;
  std::vector<Key> sample(double) const;
};
Clip readClip(const std::string &);
void saveClip(const std::string &, const Clip &);
struct Plugin {
  std::string name, kind, entry;
  std::string manifest; // the .rmeplugin in Plugins/, empty for built-in modules
  bool global = false;  // installed in the engine plugin folder (every project), not the project
  bool enabled = false; // filled in by the editor for display
};
// The *.rmeplugin manifests directly in folder; entries must lie inside folder.
std::vector<Plugin> readPlugins(const std::string &folder, bool global);
// A C# file written as an importer plugin (Rme.Importer with Extensions() and Import()).
bool isImporterSource(const std::string &csFile);
struct File {
  std::string relative;
  bool directory = false;
};
class Project {
  std::filesystem::path root_;

public:
  explicit Project(const std::string &);
  std::string root() const;
  Asset import(const std::string &source);
  std::vector<Asset> assets() const;
  Asset removeAsset(const std::string &record);
  std::vector<File> files() const;
  std::vector<Plugin> plugins() const;
  std::string path(const std::string &) const;
};
inline std::filesystem::path fromUtf8(std::string_view s) {
  return std::filesystem::path(
      std::u8string(reinterpret_cast<const char8_t *>(s.data()), s.size()));
}
std::string utf8(const std::filesystem::path &);
} // namespace rme::editor
